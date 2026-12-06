#include "mesh3d_renderer.h"
#include "pipeline_util.h"
#include <android/log.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>

#define LOGW(...) __android_log_print(ANDROID_LOG_WARN, "DeathCore", __VA_ARGS__)

namespace dcore {
namespace {

constexpr float kPi = 3.14159265358979323846f;
constexpr float kDeg2Rad = kPi / 180.f;

struct alignas(16) LightGpu {
    float posType[4];      // xyz = pos, w = type
    float poiIntensity[4]; // xyz = poi, w = intensity
    float colorSpec[4];    // rgb = color, w = specular
    float params[4];       // x = ambient, y = shininess, z = cosOuter, w = cosInner
    float extra[4];        // x = fillIntensity, y = shadowDarkness, z = castsShadows, w = 0
};

struct alignas(16) SceneUBO {
    float viewProj[16];
    float shadowViewProj[16];
    float camPosAndCount[4]; // xyz = camPos, w = float(lightCount)
    float shadowInfo[4];     // x = active (0/1), y = darkness, z = texelSize, w = bias
    float depthMap[4];       // x = customDepth (0/1), y = alpha, z = beta, w = 0
    LightGpu lights[8];
};

struct ShadowPush {
    float shadowMvp[16];
    float depthMap[4];
};

struct DrawPush {
    float world[16];
    float baseTint[4];
    float pbrParams[4];
    float modeFlags[4];
};

static_assert(sizeof(DrawPush) == 112, "DrawPush must fit 128-byte push constant limit");

std::array<float, 16> mulMat4Col(const float a[16], const float b[16]) {
    std::array<float, 16> r{};
    for (int c = 0; c < 4; ++c) {
        for (int row = 0; row < 4; ++row) {
            float s = 0.f;
            for (int k = 0; k < 4; ++k) s += a[k * 4 + row] * b[c * 4 + k];
            r[c * 4 + row] = s;
        }
    }
    return r;
}

std::array<float, 16> buildShadowViewProjVulkan(const SceneLight3D& l) {
    const Vec3f pos = l.pos;
    const Vec3f target = (l.type == 1) ? l.poi : Vec3f{0.f, 0.f, 0.f};
    Vec3f dir = target - pos;
    if (dot3(dir, dir) < 1e-4f) dir = {0.f, 0.f, 1.f};
    const Vec3f fwd = norm3(dir);
    const Vec3f worldUp = (std::fabs(fwd.y) > 0.95f) ? Vec3f{0.f, 0.f, 1.f} : Vec3f{0.f, 1.f, 0.f};
    const Vec3f right = norm3(cross3(worldUp, fwd));
    const Vec3f up = norm3(cross3(fwd, right));

    constexpr float orthoHalf = 950.f;
    constexpr float zNear = 1.f;
    constexpr float zFar = 6000.f;
    const float invHalf = 1.f / orthoHalf;
    const float invSpan = 1.f / (zFar - zNear);

    const float tR = -dot3(right, pos);
    const float tU = -dot3(up, pos);
    const float tF = -dot3(fwd, pos);

    // Vulkan clip space: x in [-1,1], y down (-up), z in [0,1]
    return {
        right.x * invHalf, -up.x * invHalf, fwd.x * invSpan, 0.f,
        right.y * invHalf, -up.y * invHalf, fwd.y * invSpan, 0.f,
        right.z * invHalf, -up.z * invHalf, fwd.z * invSpan, 0.f,
        tR * invHalf,      -tU * invHalf,   (tF - zNear) * invSpan, 1.f
    };
}

} // namespace

bool Mesh3DRenderer::createHostBuffer(VkDeviceSize size, VkBufferUsageFlags usage,
                                      const void* initialData, bool keepMapped, GpuBuffer* out) {
    if (!ctx_ || size == 0 || !out) return false;
    *out = GpuBuffer{};

    VkBufferCreateInfo bci{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    bci.size = size;
    bci.usage = usage;
    bci.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    if (vkCreateBuffer(ctx_->device(), &bci, nullptr, &out->buf) != VK_SUCCESS) return false;

    VkMemoryRequirements req{};
    vkGetBufferMemoryRequirements(ctx_->device(), out->buf, &req);
    VkMemoryAllocateInfo mai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    mai.allocationSize = req.size;
    mai.memoryTypeIndex = ctx_->findMemoryType(req.memoryTypeBits,
        VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    if (mai.memoryTypeIndex == UINT32_MAX ||
        vkAllocateMemory(ctx_->device(), &mai, nullptr, &out->mem) != VK_SUCCESS ||
        vkBindBufferMemory(ctx_->device(), out->buf, out->mem, 0) != VK_SUCCESS) {
        if (out->buf) vkDestroyBuffer(ctx_->device(), out->buf, nullptr);
        if (out->mem) vkFreeMemory(ctx_->device(), out->mem, nullptr);
        *out = GpuBuffer{};
        return false;
    }

    void* p = nullptr;
    if (initialData || keepMapped) {
        if (vkMapMemory(ctx_->device(), out->mem, 0, size, 0, &p) != VK_SUCCESS) {
            vkDestroyBuffer(ctx_->device(), out->buf, nullptr);
            vkFreeMemory(ctx_->device(), out->mem, nullptr);
            *out = GpuBuffer{};
            return false;
        }
        if (initialData) std::memcpy(p, initialData, size_t(size));
        if (!keepMapped) {
            vkUnmapMemory(ctx_->device(), out->mem);
            p = nullptr;
        }
    }
    out->size = size;
    out->mapped = p;
    return true;
}

void Mesh3DRenderer::retireBuffer(GpuBuffer& b) {
    if (b.mapped && ctx_ && b.mem) {
        vkUnmapMemory(ctx_->device(), b.mem);
        b.mapped = nullptr;
    }
    if (b.buf != VK_NULL_HANDLE || b.mem != VK_NULL_HANDLE) {
        RetiredResource rr;
        rr.frameStamp = frameStamp_;
        rr.buf = b.buf;
        rr.mem = b.mem;
        retired_.push_back(std::move(rr));
    }
    b = GpuBuffer{};
}

void Mesh3DRenderer::retireImage(GpuImage& img) {
    if (img.image != VK_NULL_HANDLE || img.view != VK_NULL_HANDLE || img.mem != VK_NULL_HANDLE) {
        RetiredResource rr;
        rr.frameStamp = frameStamp_;
        rr.image = std::move(img);
        retired_.push_back(std::move(rr));
    }
}

void Mesh3DRenderer::drainRetired(bool forceAll) {
    if (!ctx_) return;
    size_t writeIdx = 0;
    for (size_t i = 0; i < retired_.size(); ++i) {
        auto& rr = retired_[i];
        if (forceAll || (frameStamp_ >= rr.frameStamp && (frameStamp_ - rr.frameStamp) >= kRetireFrames)) {
            if (rr.buf != VK_NULL_HANDLE) vkDestroyBuffer(ctx_->device(), rr.buf, nullptr);
            if (rr.mem != VK_NULL_HANDLE) vkFreeMemory(ctx_->device(), rr.mem, nullptr);
            rr.image.destroy();
        } else {
            if (writeIdx != i) retired_[writeIdx] = std::move(rr);
            ++writeIdx;
        }
    }
    retired_.resize(writeIdx);
}

bool Mesh3DRenderer::init(VulkanContext& ctx, VkFormat outFormat,
                          const uint32_t* vsSpv, size_t vsSize,
                          const uint32_t* fsSpv, size_t fsSize,
                          const uint32_t* shadowVsSpv, size_t shadowVsSize,
                          const uint32_t* shadowFsSpv, size_t shadowFsSize) {
    shutdown();
    ctx_ = &ctx;
    outFormat_ = outFormat;
    if (!vsSpv || !fsSpv || !shadowVsSpv || !shadowFsSpv ||
        vsSize == 0 || fsSize == 0 || shadowVsSize == 0 || shadowFsSize == 0) {
        return false;
    }

    VkDevice dev = ctx.device();

    // 1. Samplers
    {
        VkSamplerCreateInfo sci{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
        sci.magFilter = VK_FILTER_LINEAR;
        sci.minFilter = VK_FILTER_LINEAR;
        sci.addressModeU = VK_SAMPLER_ADDRESS_MODE_REPEAT;
        sci.addressModeV = VK_SAMPLER_ADDRESS_MODE_REPEAT;
        sci.addressModeW = VK_SAMPLER_ADDRESS_MODE_REPEAT;
        sci.maxLod = 1.f;
        if (vkCreateSampler(dev, &sci, nullptr, &texSampler_) != VK_SUCCESS) {
            shutdown();
            return false;
        }

        sci.magFilter = VK_FILTER_NEAREST;
        sci.minFilter = VK_FILTER_NEAREST;
        sci.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        sci.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        sci.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        if (vkCreateSampler(dev, &sci, nullptr, &shadowSampler_) != VK_SUCCESS) {
            shutdown();
            return false;
        }
    }

    // 2. Fallback 1x1 white texture
    {
        const uint32_t white = 0xFFFFFFFFu;
        GpuBuffer staging;
        if (!createHostBuffer(4, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, &white, false, &staging)) {
            shutdown();
            return false;
        }
        whiteTex_ = GpuImage::create(ctx, 1, 1, VK_FORMAT_R8G8B8A8_UNORM,
            VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT);
        if (!whiteTex_.image) {
            vkDestroyBuffer(dev, staging.buf, nullptr);
            vkFreeMemory(dev, staging.mem, nullptr);
            shutdown();
            return false;
        }
        VkCommandBuffer cmd = ctx.beginOneShot();
        whiteTex_.transition(cmd, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
        VkBufferImageCopy reg{};
        reg.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        reg.imageExtent = {1, 1, 1};
        vkCmdCopyBufferToImage(cmd, staging.buf, whiteTex_.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &reg);
        whiteTex_.transition(cmd, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        ctx.endOneShot(cmd);
        vkDestroyBuffer(dev, staging.buf, nullptr);
        vkFreeMemory(dev, staging.mem, nullptr);
    }

    // 3. Descriptor Set Layout & Descriptor Pool & UBO Ring
    {
        VkDescriptorSetLayoutBinding bindings[3]{};
        bindings[0].binding = 0;
        bindings[0].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
        bindings[0].descriptorCount = 1;
        bindings[0].stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;

        bindings[1].binding = 1;
        bindings[1].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        bindings[1].descriptorCount = 1;
        bindings[1].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;

        bindings[2].binding = 2;
        bindings[2].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        bindings[2].descriptorCount = 1;
        bindings[2].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;

        VkDescriptorSetLayoutCreateInfo dlci{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
        dlci.bindingCount = 3;
        dlci.pBindings = bindings;
        if (vkCreateDescriptorSetLayout(dev, &dlci, nullptr, &dsl_) != VK_SUCCESS) {
            shutdown();
            return false;
        }

        VkDescriptorPoolSize sizes[2]{};
        sizes[0] = {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, kDescriptorSetCount};
        sizes[1] = {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, kDescriptorSetCount * 2};
        VkDescriptorPoolCreateInfo dpci{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
        dpci.maxSets = kDescriptorSetCount;
        dpci.poolSizeCount = 2;
        dpci.pPoolSizes = sizes;
        if (vkCreateDescriptorPool(dev, &dpci, nullptr, &descPool_) != VK_SUCCESS) {
            shutdown();
            return false;
        }

        std::vector<VkDescriptorSetLayout> layouts(kDescriptorSetCount, dsl_);
        descSets_.resize(kDescriptorSetCount, VK_NULL_HANDLE);
        VkDescriptorSetAllocateInfo dsai{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
        dsai.descriptorPool = descPool_;
        dsai.descriptorSetCount = kDescriptorSetCount;
        dsai.pSetLayouts = layouts.data();
        if (vkAllocateDescriptorSets(dev, &dsai, descSets_.data()) != VK_SUCCESS) {
            shutdown();
            return false;
        }

        const VkDeviceSize minAlign = std::max<VkDeviceSize>(
            64, ctx.gpuProperties().limits.minUniformBufferOffsetAlignment);
        const VkDeviceSize uboSize = sizeof(SceneUBO);
        uboStride_ = ((uboSize + minAlign - 1) / minAlign) * minAlign;
        if (!createHostBuffer(uboStride_ * kRingUboSlots, VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT,
                              nullptr, true, &uboRing_)) {
            shutdown();
            return false;
        }
    }

    // 4. Pipeline Layouts
    {
        VkPushConstantRange pcr{VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(DrawPush)};
        VkPipelineLayoutCreateInfo plci{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
        plci.setLayoutCount = 1;
        plci.pSetLayouts = &dsl_;
        plci.pushConstantRangeCount = 1;
        plci.pPushConstantRanges = &pcr;
        if (vkCreatePipelineLayout(dev, &plci, nullptr, &pipeLayout_) != VK_SUCCESS) {
            shutdown();
            return false;
        }

        VkPushConstantRange spcr{VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(ShadowPush)};
        VkPipelineLayoutCreateInfo splci{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
        splci.pushConstantRangeCount = 1;
        splci.pPushConstantRanges = &spcr;
        if (vkCreatePipelineLayout(dev, &splci, nullptr, &shadowLayout_) != VK_SUCCESS) {
            shutdown();
            return false;
        }
    }

    // 5. Shader Modules & Graphics Pipelines
    auto makeMod = [&](const uint32_t* code, size_t bytes) -> VkShaderModule {
        VkShaderModuleCreateInfo mci{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
        mci.codeSize = bytes;
        mci.pCode = code;
        VkShaderModule mod = VK_NULL_HANDLE;
        if (vkCreateShaderModule(dev, &mci, nullptr, &mod) != VK_SUCCESS) return VK_NULL_HANDLE;
        return mod;
    };

    VkShaderModule vsMod = makeMod(vsSpv, vsSize);
    VkShaderModule fsMod = makeMod(fsSpv, fsSize);
    VkShaderModule sVsMod = makeMod(shadowVsSpv, shadowVsSize);
    VkShaderModule sFsMod = makeMod(shadowFsSpv, shadowFsSize);
    if (!vsMod || !fsMod || !sVsMod || !sFsMod) {
        if (vsMod) vkDestroyShaderModule(dev, vsMod, nullptr);
        if (fsMod) vkDestroyShaderModule(dev, fsMod, nullptr);
        if (sVsMod) vkDestroyShaderModule(dev, sVsMod, nullptr);
        if (sFsMod) vkDestroyShaderModule(dev, sFsMod, nullptr);
        shutdown();
        return false;
    }

    VkVertexInputBindingDescription vbind{};
    vbind.binding = 0;
    vbind.stride = sizeof(MeshVertex);
    vbind.inputRate = VK_VERTEX_INPUT_RATE_VERTEX;

    VkVertexInputAttributeDescription vattrs[3]{};
    vattrs[0] = {0, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(MeshVertex, px)};
    vattrs[1] = {1, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(MeshVertex, nx)};
    vattrs[2] = {2, 0, VK_FORMAT_R32G32_SFLOAT,    offsetof(MeshVertex, u)};

    VkPipelineVertexInputStateCreateInfo vin{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
    vin.vertexBindingDescriptionCount = 1;
    vin.pVertexBindingDescriptions = &vbind;
    vin.vertexAttributeDescriptionCount = 3;
    vin.pVertexAttributeDescriptions = vattrs;

    VkPipelineVertexInputStateCreateInfo vinShadow{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
    vinShadow.vertexBindingDescriptionCount = 1;
    vinShadow.pVertexBindingDescriptions = &vbind;
    vinShadow.vertexAttributeDescriptionCount = 1;
    vinShadow.pVertexAttributeDescriptions = vattrs;

    VkPipelineInputAssemblyStateCreateInfo iaTri{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
    iaTri.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;

    VkPipelineInputAssemblyStateCreateInfo iaLine{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
    iaLine.topology = VK_PRIMITIVE_TOPOLOGY_LINE_LIST;

    VkPipelineViewportStateCreateInfo vp{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
    vp.viewportCount = 1;
    vp.scissorCount = 1;

    VkPipelineRasterizationStateCreateInfo rs{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
    rs.polygonMode = VK_POLYGON_MODE_FILL;
    rs.cullMode = VK_CULL_MODE_NONE;
    rs.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
    rs.lineWidth = 1.f;

    VkPipelineMultisampleStateCreateInfo ms{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
    ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;

    VkPipelineColorBlendAttachmentState blend{};
    blend.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
                           VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
    blend.blendEnable = VK_TRUE;
    blend.srcColorBlendFactor = VK_BLEND_FACTOR_ONE;
    blend.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    blend.colorBlendOp = VK_BLEND_OP_ADD;
    blend.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
    blend.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    blend.alphaBlendOp = VK_BLEND_OP_ADD;

    VkPipelineColorBlendStateCreateInfo cbColor{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
    cbColor.attachmentCount = 1;
    cbColor.pAttachments = &blend;

    VkPipelineColorBlendStateCreateInfo cbNone{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
    cbNone.attachmentCount = 0;

    VkPipelineDepthStencilStateCreateInfo ds{VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
    ds.depthTestEnable = VK_TRUE;
    ds.depthWriteEnable = VK_TRUE;
    ds.depthCompareOp = VK_COMPARE_OP_LESS_OR_EQUAL;
    ds.minDepthBounds = 0.f;
    ds.maxDepthBounds = 1.f;

    VkDynamicState dynStates[] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo dyn{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
    dyn.dynamicStateCount = 2;
    dyn.pDynamicStates = dynStates;

    VkPipelineShaderStageCreateInfo stagesColor[2]{};
    stagesColor[0] = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_VERTEX_BIT, vsMod, "main", nullptr};
    stagesColor[1] = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_FRAGMENT_BIT, fsMod, "main", nullptr};

    VkPipelineRenderingCreateInfo rciColor{VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO};
    rciColor.colorAttachmentCount = 1;
    rciColor.pColorAttachmentFormats = &outFormat_;
    rciColor.depthAttachmentFormat = VK_FORMAT_D32_SFLOAT;

    VkGraphicsPipelineCreateInfo pci{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
    pci.pNext = &rciColor;
    pci.stageCount = 2;
    pci.pStages = stagesColor;
    pci.pVertexInputState = &vin;
    pci.pInputAssemblyState = &iaTri;
    pci.pViewportState = &vp;
    pci.pRasterizationState = &rs;
    pci.pMultisampleState = &ms;
    pci.pDepthStencilState = &ds;
    pci.pColorBlendState = &cbColor;
    pci.pDynamicState = &dyn;
    pci.layout = pipeLayout_;

    const VkResult r1 = vkCreateGraphicsPipelines(dev, ctx.pipelineCache(), 1, &pci, nullptr, &colorTriPipe_);
    pci.pInputAssemblyState = &iaLine;
    const VkResult r2 = vkCreateGraphicsPipelines(dev, ctx.pipelineCache(), 1, &pci, nullptr, &colorWirePipe_);

    VkPipelineShaderStageCreateInfo stagesShadow[2]{};
    stagesShadow[0] = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_VERTEX_BIT, sVsMod, "main", nullptr};
    stagesShadow[1] = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_FRAGMENT_BIT, sFsMod, "main", nullptr};

    VkPipelineRenderingCreateInfo rciShadow{VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO};
    rciShadow.colorAttachmentCount = 0;
    rciShadow.depthAttachmentFormat = VK_FORMAT_D32_SFLOAT;

    pci.pNext = &rciShadow;
    pci.pStages = stagesShadow;
    pci.pVertexInputState = &vinShadow;
    pci.pInputAssemblyState = &iaTri;
    pci.pColorBlendState = &cbNone;
    pci.layout = shadowLayout_;
    const VkResult r3 = vkCreateGraphicsPipelines(dev, ctx.pipelineCache(), 1, &pci, nullptr, &shadowPipe_);

    vkDestroyShaderModule(dev, vsMod, nullptr);
    vkDestroyShaderModule(dev, fsMod, nullptr);
    vkDestroyShaderModule(dev, sVsMod, nullptr);
    vkDestroyShaderModule(dev, sFsMod, nullptr);

    if (r1 != VK_SUCCESS || r2 != VK_SUCCESS || r3 != VK_SUCCESS) {
        LOGW("Mesh3DRenderer: fallo creando pipelines (%d, %d, %d)", int(r1), int(r2), int(r3));
        shutdown();
        return false;
    }

    if (!ensureShadowTarget()) {
        shutdown();
        return false;
    }
    return true;
}

void Mesh3DRenderer::shutdown() {
    if (!ctx_) return;
    VkDevice dev = ctx_->device();
    for (auto& [sig, cm] : cache_) {
        retireBuffer(cm.vb);
        retireBuffer(cm.triIb);
        retireBuffer(cm.wireIb);
        for (auto& img : cm.textures) retireImage(img);
    }
    cache_.clear();

    if (uboRing_.mapped && uboRing_.mem) vkUnmapMemory(dev, uboRing_.mem);
    if (uboRing_.buf) vkDestroyBuffer(dev, uboRing_.buf, nullptr);
    if (uboRing_.mem) vkFreeMemory(dev, uboRing_.mem, nullptr);
    uboRing_ = GpuBuffer{};

    drainRetired(true);

    depthTex_.destroy();
    shadowTex_.destroy();
    whiteTex_.destroy();

    if (colorTriPipe_)  vkDestroyPipeline(dev, colorTriPipe_, nullptr);
    if (colorWirePipe_) vkDestroyPipeline(dev, colorWirePipe_, nullptr);
    if (shadowPipe_)    vkDestroyPipeline(dev, shadowPipe_, nullptr);
    if (pipeLayout_)    vkDestroyPipelineLayout(dev, pipeLayout_, nullptr);
    if (shadowLayout_)  vkDestroyPipelineLayout(dev, shadowLayout_, nullptr);
    if (descPool_)      vkDestroyDescriptorPool(dev, descPool_, nullptr);
    if (dsl_)           vkDestroyDescriptorSetLayout(dev, dsl_, nullptr);
    if (texSampler_)    vkDestroySampler(dev, texSampler_, nullptr);
    if (shadowSampler_) vkDestroySampler(dev, shadowSampler_, nullptr);

    colorTriPipe_ = colorWirePipe_ = shadowPipe_ = VK_NULL_HANDLE;
    pipeLayout_ = shadowLayout_ = VK_NULL_HANDLE;
    descPool_ = VK_NULL_HANDLE;
    dsl_ = VK_NULL_HANDLE;
    texSampler_ = shadowSampler_ = VK_NULL_HANDLE;
    descSets_.clear();
    ctx_ = nullptr;
}

void Mesh3DRenderer::beginFrame() {
    ++frameStamp_;
    drainRetired(false);
}

bool Mesh3DRenderer::ensureDepthTarget(uint32_t w, uint32_t h) {
    if (depthTex_.image && depthTex_.width == w && depthTex_.height == h) return true;
    retireImage(depthTex_);
    depthTex_ = GpuImage::create(*ctx_, w, h, VK_FORMAT_D32_SFLOAT,
                                 VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT);
    return depthTex_.image != VK_NULL_HANDLE;
}

bool Mesh3DRenderer::ensureShadowTarget() {
    if (shadowTex_.image) return true;
    shadowTex_ = GpuImage::create(*ctx_, kShadowSize, kShadowSize, VK_FORMAT_D32_SFLOAT,
                                  VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT);
    return shadowTex_.image != VK_NULL_HANDLE;
}

void Mesh3DRenderer::evictOldestIfNeeded() {
    while (cache_.size() >= kMaxCachedMeshes) {
        auto oldestIt = cache_.end();
        for (auto it = cache_.begin(); it != cache_.end(); ++it) {
            if (oldestIt == cache_.end() || it->second.lastUsedFrame < oldestIt->second.lastUsedFrame)
                oldestIt = it;
        }
        if (oldestIt == cache_.end()) break;
        retireBuffer(oldestIt->second.vb);
        retireBuffer(oldestIt->second.triIb);
        retireBuffer(oldestIt->second.wireIb);
        for (auto& img : oldestIt->second.textures) retireImage(img);
        cache_.erase(oldestIt);
    }
}

const Mesh3DRenderer::CachedMesh* Mesh3DRenderer::ensureMeshCached(
    VkCommandBuffer cmd, const PreparedMeshAsset& asset) {
    if (asset.signature != 0) {
        auto it = cache_.find(asset.signature);
        if (it != cache_.end()) {
            it->second.lastUsedFrame = frameStamp_;
            return &it->second;
        }
    }

    const auto& mesh = asset.mesh;
    if (mesh.vertices.empty() || mesh.indices.size() < 3) return nullptr;

    evictOldestIfNeeded();

    CachedMesh cm;
    cm.signature = asset.signature;
    cm.lastUsedFrame = frameStamp_;
    cm.vertexCount = uint32_t(mesh.vertices.size());
    cm.triIndexCount = uint32_t(mesh.indices.size());

    if (!createHostBuffer(VkDeviceSize(cm.vertexCount) * sizeof(MeshVertex),
                          VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, mesh.vertices.data(), false, &cm.vb)) {
        return nullptr;
    }

    if (!createHostBuffer(VkDeviceSize(cm.triIndexCount) * sizeof(uint32_t),
                          VK_BUFFER_USAGE_INDEX_BUFFER_BIT, mesh.indices.data(), false, &cm.triIb)) {
        retireBuffer(cm.vb);
        return nullptr;
    }

    std::vector<uint32_t> wireIndices;
    wireIndices.reserve(mesh.indices.size() * 2);
    for (size_t i = 0; i + 2 < mesh.indices.size(); i += 3) {
        const uint32_t i0 = mesh.indices[i];
        const uint32_t i1 = mesh.indices[i + 1];
        const uint32_t i2 = mesh.indices[i + 2];
        wireIndices.push_back(i0); wireIndices.push_back(i1);
        wireIndices.push_back(i1); wireIndices.push_back(i2);
        wireIndices.push_back(i2); wireIndices.push_back(i0);
    }
    cm.wireIndexCount = uint32_t(wireIndices.size());
    if (cm.wireIndexCount > 0) {
        if (!createHostBuffer(VkDeviceSize(cm.wireIndexCount) * sizeof(uint32_t),
                              VK_BUFFER_USAGE_INDEX_BUFFER_BIT, wireIndices.data(), false, &cm.wireIb)) {
            retireBuffer(cm.vb);
            retireBuffer(cm.triIb);
            return nullptr;
        }
    }

    cm.textures.resize(asset.textures.size());
    for (size_t ti = 0; ti < asset.textures.size(); ++ti) {
        const auto& stex = asset.textures[ti];
        if (stex.width == 0 || stex.height == 0 ||
            stex.rgba.size() < size_t(stex.width) * stex.height * 4) {
            continue;
        }
        GpuImage tex = GpuImage::create(*ctx_, stex.width, stex.height, VK_FORMAT_R8G8B8A8_UNORM,
            VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT);
        if (!tex.image) continue;

        GpuBuffer staging;
        const VkDeviceSize bytes = VkDeviceSize(stex.width) * stex.height * 4;
        if (!createHostBuffer(bytes, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, stex.rgba.data(), false, &staging)) {
            tex.destroy();
            continue;
        }
        tex.transition(cmd, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
        VkBufferImageCopy reg{};
        reg.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        reg.imageExtent = {stex.width, stex.height, 1};
        vkCmdCopyBufferToImage(cmd, staging.buf, tex.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &reg);
        tex.transition(cmd, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        retireBuffer(staging);
        cm.textures[ti] = std::move(tex);
    }

    auto [ins, ok] = cache_.emplace(asset.signature, std::move(cm));
    return ok ? &ins->second : nullptr;
}

bool Mesh3DRenderer::drawScene(VkCommandBuffer cmd, const Scene3DFrame& scene, GpuImage& target,
                               const Mesh3DRenderOptions& opts) {
    if (!isValid() || !cmd || !target.image || target.width == 0 || target.height == 0)
        return false;
    if (scene.objects.empty()) return true;

    // 1. Subir geometría y texturas al caché GPU (antes de abrir cualquier RenderPass)
    std::vector<const CachedMesh*> meshes(scene.objects.size(), nullptr);
    for (size_t i = 0; i < scene.objects.size(); ++i) {
        if (!scene.objects[i].asset) continue;
        meshes[i] = ensureMeshCached(cmd, *scene.objects[i].asset);
    }

    // 2. Shadow map (cuando hay >1 objeto o lo pide el modo)
    bool shadowActive = false;
    float shadowDarkness = 0.65f;
    std::array<float, 16> shadowVp{};
    shadowVp[0] = shadowVp[5] = shadowVp[10] = shadowVp[15] = 1.f;
    if ((scene.objects.size() > 1 || opts.shadowsOnSingleMesh) && ensureShadowTarget()) {
        for (const auto& l : scene.lights) {
            if (l.castsShadows && l.type != 3 && l.intensity > 0.01f) {
                shadowActive = true;
                shadowDarkness = std::clamp(l.shadowDarkness, 0.f, 1.f);
                shadowVp = buildShadowViewProjVulkan(l);
                break;
            }
        }
    }

    if (shadowActive) {
        shadowTex_.transition(cmd, VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL);
        VkRenderingAttachmentInfo sDepthAtt{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
        sDepthAtt.imageView = shadowTex_.view;
        sDepthAtt.imageLayout = VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL;
        sDepthAtt.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
        sDepthAtt.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        sDepthAtt.clearValue.depthStencil = {1.f, 0};

        VkRenderingInfo sri{VK_STRUCTURE_TYPE_RENDERING_INFO};
        sri.renderArea = {{0, 0}, {kShadowSize, kShadowSize}};
        sri.layerCount = 1;
        sri.pDepthAttachment = &sDepthAtt;

        vkCmdBeginRendering(cmd, &sri);
        VkViewport vp{0.f, 0.f, float(kShadowSize), float(kShadowSize), 0.f, 1.f};
        vkCmdSetViewport(cmd, 0, 1, &vp);
        VkRect2D sc{{0, 0}, {kShadowSize, kShadowSize}};
        vkCmdSetScissor(cmd, 0, 1, &sc);
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, shadowPipe_);

        for (size_t i = 0; i < scene.objects.size(); ++i) {
            const CachedMesh* cm = meshes[i];
            if (!cm || cm->triIndexCount == 0) continue;
            ShadowPush sp{};
            const auto mvp = mulMat4Col(shadowVp.data(), scene.objects[i].worldModel.m);
            std::memcpy(sp.shadowMvp, mvp.data(), 64);
            vkCmdPushConstants(cmd, shadowLayout_, VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(ShadowPush), &sp);
            const VkDeviceSize off = 0;
            vkCmdBindVertexBuffers(cmd, 0, 1, &cm->vb.buf, &off);
            vkCmdBindIndexBuffer(cmd, cm->triIb.buf, 0, VK_INDEX_TYPE_UINT32);
            vkCmdDrawIndexed(cmd, cm->triIndexCount, 1, 0, 0, 0);
        }
        vkCmdEndRendering(cmd);
    }
    shadowTex_.transition(cmd, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);

    // 3. Profundidad de escena (propia o compartida con Compositor)
    GpuImage* depthTarget = opts.sharedDepth;
    if (!depthTarget || !depthTarget->image ||
        depthTarget->width != target.width || depthTarget->height != target.height) {
        if (!ensureDepthTarget(target.width, target.height)) return false;
        depthTarget = &depthTex_;
    }
    depthTarget->transition(cmd, VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL);

    const bool isolated = opts.isolateTarget && scene.targetIndex >= 0 &&
                          size_t(scene.targetIndex) < scene.objects.size();

    // Si aislamos el objeto objetivo pero hay otros 3D en escena, pre-llenamos Z con los
    // no-objetivo para obtener recorte por intersección real sin ensuciar el buffer de color.
    bool depthCleared = !opts.clearDepth;
    if (isolated && scene.objects.size() > 1) {
        VkRenderingAttachmentInfo dPreAtt{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
        dPreAtt.imageView = depthTarget->view;
        dPreAtt.imageLayout = VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL;
        dPreAtt.loadOp = opts.clearDepth ? VK_ATTACHMENT_LOAD_OP_CLEAR : VK_ATTACHMENT_LOAD_OP_LOAD;
        dPreAtt.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        dPreAtt.clearValue.depthStencil = {1.f, 0};

        VkRenderingInfo dri{VK_STRUCTURE_TYPE_RENDERING_INFO};
        dri.renderArea = {{0, 0}, {target.width, target.height}};
        dri.layerCount = 1;
        dri.pDepthAttachment = &dPreAtt;

        vkCmdBeginRendering(cmd, &dri);
        VkViewport vp{0.f, 0.f, float(target.width), float(target.height), 0.f, 1.f};
        vkCmdSetViewport(cmd, 0, 1, &vp);
        VkRect2D sc{{0, 0}, {target.width, target.height}};
        vkCmdSetScissor(cmd, 0, 1, &sc);
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, shadowPipe_);

        for (size_t i = 0; i < scene.objects.size(); ++i) {
            if (int(i) == scene.targetIndex) continue;
            const CachedMesh* cm = meshes[i];
            if (!cm || cm->triIndexCount == 0) continue;
            ShadowPush sp{};
            const auto mvp = mulMat4Col(scene.camera.viewProj.data(), scene.objects[i].worldModel.m);
            std::memcpy(sp.shadowMvp, mvp.data(), 64);
            sp.depthMap[0] = opts.depthMapEnabled ? 1.f : 0.f;
            sp.depthMap[1] = opts.depthAlpha;
            sp.depthMap[2] = opts.depthBeta;
            vkCmdPushConstants(cmd, shadowLayout_, VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(ShadowPush), &sp);
            const VkDeviceSize off = 0;
            vkCmdBindVertexBuffers(cmd, 0, 1, &cm->vb.buf, &off);
            vkCmdBindIndexBuffer(cmd, cm->triIb.buf, 0, VK_INDEX_TYPE_UINT32);
            vkCmdDrawIndexed(cmd, cm->triIndexCount, 1, 0, 0, 0);
        }
        vkCmdEndRendering(cmd);
        depthCleared = true;
    }

    // 4. Rellenar SceneUBO para este frame
    const uint32_t uboSlot = (uboCursor_++) % kRingUboSlots;
    const VkDeviceSize uboOffset = VkDeviceSize(uboSlot) * uboStride_;
    SceneUBO ubo{};
    std::memcpy(ubo.viewProj, scene.camera.viewProj.data(), 64);
    std::memcpy(ubo.shadowViewProj, shadowVp.data(), 64);
    const size_t lightCount = std::min<size_t>(8, scene.lights.size());
    ubo.camPosAndCount[0] = scene.camera.pos.x;
    ubo.camPosAndCount[1] = scene.camera.pos.y;
    ubo.camPosAndCount[2] = scene.camera.pos.z;
    ubo.camPosAndCount[3] = float(lightCount);
    ubo.shadowInfo[0] = shadowActive ? 1.f : 0.f;
    ubo.shadowInfo[1] = shadowDarkness;
    ubo.shadowInfo[2] = 1.f / float(kShadowSize);
    ubo.shadowInfo[3] = 0.0025f;
    ubo.depthMap[0] = opts.depthMapEnabled ? 1.f : 0.f;
    ubo.depthMap[1] = opts.depthAlpha;
    ubo.depthMap[2] = opts.depthBeta;
    ubo.depthMap[3] = 0.f;

    for (size_t li = 0; li < lightCount; ++li) {
        const auto& sl = scene.lights[li];
        auto& gl = ubo.lights[li];
        gl.posType[0] = sl.pos.x;
        gl.posType[1] = sl.pos.y;
        gl.posType[2] = sl.pos.z;
        gl.posType[3] = float(sl.type);
        gl.poiIntensity[0] = sl.poi.x;
        gl.poiIntensity[1] = sl.poi.y;
        gl.poiIntensity[2] = sl.poi.z;
        gl.poiIntensity[3] = sl.intensity;
        gl.colorSpec[0] = sl.color.x;
        gl.colorSpec[1] = sl.color.y;
        gl.colorSpec[2] = sl.color.z;
        gl.colorSpec[3] = sl.specular;

        const float halfCone = sl.coneAngleDeg * 0.5f * kDeg2Rad;
        const float cosOuter = std::cos(halfCone);
        const float cosInner = std::cos(halfCone * std::max(0.05f, 1.f - (sl.coneFeather / 100.f) * 0.85f));
        gl.params[0] = sl.ambient;
        gl.params[1] = sl.shininess;
        gl.params[2] = cosOuter;
        gl.params[3] = cosInner;
        gl.extra[0] = sl.fillIntensity;
        gl.extra[1] = sl.shadowDarkness;
        gl.extra[2] = sl.castsShadows ? 1.f : 0.f;
        gl.extra[3] = 0.f;
    }
    std::memcpy(static_cast<uint8_t*>(uboRing_.mapped) + uboOffset, &ubo, sizeof(SceneUBO));

    // 5. Pase principal PBR (color + Z-buffer D32)
    target.transition(cmd, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);

    VkRenderingAttachmentInfo colorAtt{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
    colorAtt.imageView = target.view;
    colorAtt.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    colorAtt.loadOp = opts.clearColor ? VK_ATTACHMENT_LOAD_OP_CLEAR : VK_ATTACHMENT_LOAD_OP_LOAD;
    colorAtt.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    colorAtt.clearValue.color = {{0.f, 0.f, 0.f, 0.f}};

    VkRenderingAttachmentInfo depthAtt{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
    depthAtt.imageView = depthTarget->view;
    depthAtt.imageLayout = VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL;
    depthAtt.loadOp = depthCleared ? VK_ATTACHMENT_LOAD_OP_LOAD : VK_ATTACHMENT_LOAD_OP_CLEAR;
    depthAtt.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    depthAtt.clearValue.depthStencil = {1.f, 0};

    VkRenderingInfo cri{VK_STRUCTURE_TYPE_RENDERING_INFO};
    cri.renderArea = {{0, 0}, {target.width, target.height}};
    cri.layerCount = 1;
    cri.colorAttachmentCount = 1;
    cri.pColorAttachments = &colorAtt;
    cri.pDepthAttachment = &depthAtt;

    vkCmdBeginRendering(cmd, &cri);
    VkViewport vp{0.f, 0.f, float(target.width), float(target.height), 0.f, 1.f};
    vkCmdSetViewport(cmd, 0, 1, &vp);
    VkRect2D sc{{0, 0}, {target.width, target.height}};
    vkCmdSetScissor(cmd, 0, 1, &sc);

    const size_t startObj = isolated ? size_t(scene.targetIndex) : 0;
    const size_t endObj   = isolated ? (startObj + 1) : scene.objects.size();

    for (size_t oi = startObj; oi < endObj; ++oi) {
        const auto& obj = scene.objects[oi];
        const CachedMesh* cm = meshes[oi];
        if (!cm || !obj.asset || cm->vertexCount == 0) continue;

        const auto& mesh = obj.asset->mesh;
        const auto& st = obj.params;
        const VkDeviceSize vbOff = 0;
        vkCmdBindVertexBuffers(cmd, 0, 1, &cm->vb.buf, &vbOff);

        if (st.wireframe && cm->wireIndexCount > 0) {
            vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, colorWirePipe_);
            vkCmdBindIndexBuffer(cmd, cm->wireIb.buf, 0, VK_INDEX_TYPE_UINT32);

            VkDescriptorSet set = descSets_[(descCursor_++) % kDescriptorSetCount];
            VkDescriptorBufferInfo bInfo{uboRing_.buf, uboOffset, sizeof(SceneUBO)};
            VkDescriptorImageInfo aInfo{texSampler_, whiteTex_.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
            VkDescriptorImageInfo sInfo{shadowSampler_, shadowTex_.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
            VkWriteDescriptorSet writes[3]{};
            writes[0] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, set, 0, 0, 1, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, nullptr, &bInfo, nullptr};
            writes[1] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, set, 1, 0, 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &aInfo, nullptr, nullptr};
            writes[2] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, set, 2, 0, 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &sInfo, nullptr, nullptr};
            vkUpdateDescriptorSets(ctx_->device(), 3, writes, 0, nullptr);
            vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeLayout_, 0, 1, &set, 0, nullptr);

            DrawPush push{};
            std::memcpy(push.world, obj.worldModel.m, 64);
            push.modeFlags[0] = 1.f;
            push.modeFlags[1] = st.tint[0];
            push.modeFlags[2] = st.tint[1];
            push.modeFlags[3] = st.tint[2];
            vkCmdPushConstants(cmd, pipeLayout_, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
                               0, sizeof(DrawPush), &push);
            vkCmdDrawIndexed(cmd, cm->wireIndexCount, 1, 0, 0, 0);
            continue;
        }

        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, colorTriPipe_);
        vkCmdBindIndexBuffer(cmd, cm->triIb.buf, 0, VK_INDEX_TYPE_UINT32);

        for (const auto& sm : mesh.submeshes) {
            if (sm.indexCount < 3) continue;
            const size_t mi = (sm.materialIndex >= 0 && size_t(sm.materialIndex) < mesh.materials.size())
                                  ? size_t(sm.materialIndex) : 0;
            const auto& mat = mesh.materials[mi];

            VkImageView albedoView = whiteTex_.view;
            if (mi < cm->textures.size() && cm->textures[mi].view != VK_NULL_HANDLE)
                albedoView = cm->textures[mi].view;

            VkDescriptorSet set = descSets_[(descCursor_++) % kDescriptorSetCount];
            VkDescriptorBufferInfo bInfo{uboRing_.buf, uboOffset, sizeof(SceneUBO)};
            VkDescriptorImageInfo aInfo{texSampler_, albedoView, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
            VkDescriptorImageInfo sInfo{shadowSampler_, shadowTex_.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
            VkWriteDescriptorSet writes[3]{};
            writes[0] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, set, 0, 0, 1, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, nullptr, &bInfo, nullptr};
            writes[1] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, set, 1, 0, 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &aInfo, nullptr, nullptr};
            writes[2] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, set, 2, 0, 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &sInfo, nullptr, nullptr};
            vkUpdateDescriptorSets(ctx_->device(), 3, writes, 0, nullptr);
            vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeLayout_, 0, 1, &set, 0, nullptr);

            const float metallic = std::clamp(st.metallic >= 0.0 ? float(st.metallic) : mat.metallic, 0.f, 1.f);
            const float roughness = std::clamp(st.roughness >= 0.0 ? float(st.roughness) : mat.roughness, 0.06f, 0.98f);

            DrawPush push{};
            std::memcpy(push.world, obj.worldModel.m, 64);
            push.baseTint[0] = mat.baseColor[0] * st.tint[0];
            push.baseTint[1] = mat.baseColor[1] * st.tint[1];
            push.baseTint[2] = mat.baseColor[2] * st.tint[2];
            push.baseTint[3] = mat.baseColor[3];
            push.pbrParams[0] = metallic;
            push.pbrParams[1] = roughness;
            push.pbrParams[2] = float(st.rimIntensity);
            push.pbrParams[3] = obj.acceptLights ? 1.f : 0.f;
            push.modeFlags[0] = 0.f;
            push.modeFlags[1] = st.tint[0];
            push.modeFlags[2] = st.tint[1];
            push.modeFlags[3] = st.tint[2];

            vkCmdPushConstants(cmd, pipeLayout_, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
                               0, sizeof(DrawPush), &push);
            vkCmdDrawIndexed(cmd, sm.indexCount, 1, sm.firstIndex, 0, 0);
        }
    }

    vkCmdEndRendering(cmd);
    return true;
}

} // namespace dcore
