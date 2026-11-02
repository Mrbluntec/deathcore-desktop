#include "effect_node.h"
#include "pipeline_util.h"
#include "../effects/effect_registry.h"
#include "../effects/catalog.h" // loadSpv, assetManager()
#include <algorithm>
#include <mutex>

namespace dcore {

bool GpuEffectNode::init(VulkanContext& ctx,
                      const char* vsAsset, const char* fsAsset,
                      size_t pushSize, const char* typeName,
                      uint32_t extraCombinedSamplers, const char* sharedProgramKey,
                      VkFormat colorFormat) {
    if (pushSize > kMaxPush) return false;
    ctx_ = &ctx;
    typeName_ = typeName;

    // El caché de programas vive hasta el fin del proceso y lo consultan
    // TODOS los hilos que crean efectos (el motor al clonar, la cola de
    // exportación al montar el dibujo de una precomposición): la consulta y
    // la primera compilación van juntas bajo un cerrojo (es raro: solo se
    // entra a compilar una vez por efecto y formato).
    static std::mutex cacheMtx;
    std::lock_guard lk(cacheMtx);
    auto& cache = programCache();
    // El formato del attachment: el del efecto o, si no lo dice, el del
    // espacio de trabajo. La clave lo lleva: el mismo efecto en RGBA8 y en
    // RGBA16F son dos pipelines distintos.
    const VkFormat fmt = colorFormat != VK_FORMAT_UNDEFINED ? colorFormat : ctx.workspaceFormat;
    const std::string cacheKey = (sharedProgramKey ? sharedProgramKey : typeName_) + "#" +
                                 std::to_string(int(fmt));
    if (auto it = cache.find(cacheKey); it != cache.end()) {
        // hit: otra instancia de este tipo ya compiló el pipeline. Ni siquiera
        // tocamos AAssetManager — el caso caliente (clone() en cada COW-copy
        // de la timeline) no hace I/O alguna.
        prog_ = &it->second;
        return prog_->pipeline != VK_NULL_HANDLE;
    }

    // miss: primera vez que se ve este tipo de efecto en el proceso. Recién
    // aquí se paga el costo de leer los .spv del APK.
    auto vs = loadSpv(assetManager(), vsAsset);
    auto fs = loadSpv(assetManager(), fsAsset);
    if (vs.empty() || fs.empty()) return false;

    GpuProgram prog;
    prog.pushSize = pushSize;

    std::vector<VkDescriptorSetLayoutBinding> bindings(1 + extraCombinedSamplers);
    for (uint32_t i = 0; i < bindings.size(); ++i) {
        bindings[i] = {};
        bindings[i].binding = i;
        bindings[i].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        bindings[i].descriptorCount = 1;
        bindings[i].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    }
    VkDescriptorSetLayoutCreateInfo dci{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    dci.bindingCount = uint32_t(bindings.size());
    dci.pBindings = bindings.data();
    if (vkCreateDescriptorSetLayout(ctx.device(), &dci, nullptr, &prog.dsl) != VK_SUCCESS)
        return false;

    // pushSize==0: efectos sin push-constants (ej. CurvesEffect, que solo
    // necesita las 2 texturas — la curva ya viene horneada en la LUT). El
    // spec exige rango > 0 si pushConstantRangeCount > 0, así que el rango
    // se omite entero en vez de crear uno de tamaño 0.
    VkPushConstantRange pcr{VK_SHADER_STAGE_FRAGMENT_BIT, 0, uint32_t(pushSize)};
    VkPipelineLayoutCreateInfo lci{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    lci.setLayoutCount = 1;
    lci.pSetLayouts = &prog.dsl;
    if (pushSize > 0) {
        lci.pushConstantRangeCount = 1;
        lci.pPushConstantRanges = &pcr;
    }
    if (vkCreatePipelineLayout(ctx.device(), &lci, nullptr, &prog.layout) != VK_SUCCESS) {
        vkDestroyDescriptorSetLayout(ctx.device(), prog.dsl, nullptr); // leak previo
        return false;
    }

    VkSamplerCreateInfo sci{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
    sci.magFilter = sci.minFilter = VK_FILTER_LINEAR;
    sci.addressModeU = sci.addressModeV = sci.addressModeW =
        VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    sci.maxLod = 1.f;
    if (vkCreateSampler(ctx.device(), &sci, nullptr, &prog.sampler) != VK_SUCCESS) {
        vkDestroyPipelineLayout(ctx.device(), prog.layout, nullptr); // leak previo
        vkDestroyDescriptorSetLayout(ctx.device(), prog.dsl, nullptr);
        return false;
    }

    prog.pipeline = buildFullscreenPipeline(ctx, vs.data(), vs.size() * 4, fs.data(), fs.size() * 4,
                                            prog.layout, fmt, nullptr);
    if (!prog.pipeline) {
        vkDestroySampler(ctx.device(), prog.sampler, nullptr); // leak previo
        vkDestroyPipelineLayout(ctx.device(), prog.layout, nullptr);
        vkDestroyDescriptorSetLayout(ctx.device(), prog.dsl, nullptr);
        return false;
    }

    auto res = cache.emplace(cacheKey, prog);
    prog_ = &res.first->second;
    return true;
}

void GpuEffectNode::fallbackCopy(VkCommandBuffer cmd, GpuImage& in, GpuImage& out) {
    in.transition(cmd, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
    out.transition(cmd, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    VkImageCopy ic{};
    ic.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    ic.dstSubresource = ic.srcSubresource;
    ic.extent = {std::min(in.width, out.width), std::min(in.height, out.height), 1};
    vkCmdCopyImage(cmd, in.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                   out.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &ic);
}

void GpuEffectNode::apply(VkCommandBuffer cmd, GpuImage& in, GpuImage& out,
                       DescriptorPool& pool, TimeUs t) {
    // Guard anti-crash: init() pudo fallar silencioso (SPIR-V ausente, OOM
    // del driver) — prog_ null → null deref en prog_->dsl. Degradar a
    // passthrough es lo mismo que hace un stall de decoder: la capa se
    // salta, el frame sigue, nada se cae.
    if (!isValid()) { fallbackCopy(cmd, in, out); return; }
    VkDescriptorSet set = pool.alloc(prog_->dsl);
    if (set == VK_NULL_HANDLE) { fallbackCopy(cmd, in, out); return; } // pool agotado
    VkDescriptorImageInfo ii{prog_->sampler, in.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    VkWriteDescriptorSet w{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
    w.dstSet = set;
    w.dstBinding = 0;
    w.descriptorCount = 1;
    w.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    w.pImageInfo = &ii;
    vkUpdateDescriptorSets(ctx_->device(), 1, &w, 0, nullptr);

    in.transition(cmd, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    out.transition(cmd, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);

    VkRenderingAttachmentInfo att{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
    att.imageView = out.view;
    att.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    att.loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    att.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    VkRenderingInfo ri{VK_STRUCTURE_TYPE_RENDERING_INFO};
    ri.renderArea = {{0, 0}, {out.width, out.height}};
    ri.layerCount = 1;
    ri.colorAttachmentCount = 1;
    ri.pColorAttachments = &att;

    uint8_t pushBlock[kMaxPush];
    fillParams(t, pushBlock);

    vkCmdBeginRendering(cmd, &ri);
    VkViewport vp{0, 0, float(out.width), float(out.height), 0.f, 1.f};
    vkCmdSetViewport(cmd, 0, 1, &vp);
    VkRect2D sc{{0, 0}, {out.width, out.height}};
    vkCmdSetScissor(cmd, 0, 1, &sc);
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, prog_->pipeline);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, prog_->layout,
                            0, 1, &set, 0, nullptr);
    if (prog_->pushSize > 0) {
        vkCmdPushConstants(cmd, prog_->layout, VK_SHADER_STAGE_FRAGMENT_BIT,
                           0, uint32_t(prog_->pushSize), pushBlock);
    }
    vkCmdDraw(cmd, 3, 1, 0, 0);
    vkCmdEndRendering(cmd);
}

void GpuEffectNode::destroySharedPrograms(VulkanContext& ctx) {
    auto& cache = programCache();
    for (auto& [name, p] : cache) {
        if (p.pipeline) vkDestroyPipeline(ctx.device(), p.pipeline, nullptr);
        if (p.layout) vkDestroyPipelineLayout(ctx.device(), p.layout, nullptr);
        if (p.dsl) vkDestroyDescriptorSetLayout(ctx.device(), p.dsl, nullptr);
        if (p.sampler) vkDestroySampler(ctx.device(), p.sampler, nullptr);
    }
    cache.clear();
}

} // namespace dcore
