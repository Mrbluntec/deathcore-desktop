#include "path_renderer.h"
#include <android/log.h>
#include <algorithm>
#include <cstring>
#include <vector>

#define LOGW(...) __android_log_print(ANDROID_LOG_WARN, "DeathCore", __VA_ARGS__)

namespace dcore {

namespace {

// Los bits del stencil que usa este renderizador:
//   · bit 2 (0x04): la cobertura del RELLENO (se invierte: dentro = 1).
//   · bit 1 (0x02): la unión del TRAZO (MAX con referencia 1: el solape de
//     los tramos no se acumula, la unión sale una sola vez).
constexpr uint8_t kFillBit = 0x04;

// Los dos aspectos de un formato combinado (profundidad y stencil en la
// misma imagen: el spec no admite separarlos sin separateDepthStencilLayouts).
constexpr VkImageAspectFlags kDepthStencilAspect =
    VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT;
constexpr uint8_t kStrokeBit = 0x02;

// El formato del stencil. No todos lo admiten: en Apple (MoltenVK) el
// D24_UNORM_S8_UINT NO está soportado, y si el pipeline se crea con un
// formato que no existe, la creación falla y no se dibuja NADA (sin error
// visible: el pipeline sale nulo). Por eso se pregunta a la GPU.
//
// Se prefiere el S8_UINT (solo stencil): así la imagen no lleva profundidad
// y el stencil va en su propio adjunto.
VkFormat pickStencilFormat(VulkanContext& ctx) {
    const VkFormat candidates[] = {
        VK_FORMAT_S8_UINT,
        VK_FORMAT_D32_SFLOAT_S8_UINT,
        VK_FORMAT_D24_UNORM_S8_UINT,
        VK_FORMAT_D16_UNORM_S8_UINT,
    };
    for (VkFormat f : candidates) {
        VkFormatProperties p{};
        vkGetPhysicalDeviceFormatProperties(ctx.gpu(), f, &p);
        if (p.optimalTilingFeatures & VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT) return f;
    }
    return VK_FORMAT_UNDEFINED;
}

} // namespace

bool PathRenderer::init(VulkanContext& ctx, uint32_t w, uint32_t h, VkFormat colorFormat,
                        const uint32_t* vsSpv, size_t vsSize, const uint32_t* fsSpv, size_t fsSize) {
    destroy();
    ctx_ = &ctx;
    w_ = w; h_ = h;
    colorFormat_ = colorFormat;
    stencilFormat_ = pickStencilFormat(ctx);
    if (stencilFormat_ == VK_FORMAT_UNDEFINED) {
        LOGW("PathRenderer: esta GPU no admite ningún formato de stencil");
        destroy();
        return false;
    }
    // Con un formato combinado (profundidad y stencil en la misma imagen) el
    // stencil va con AMBOS aspectos: el spec no admite separarlos salvo que
    // la máquina tenga separateDepthStencilLayouts.
    combinedStencil_ = stencilFormat_ != VK_FORMAT_S8_UINT;
    if (!createPipelines(vsSpv, vsSize, fsSpv, fsSize)) { destroy(); return false; }
    if (!createImages()) { destroy(); return false; }
    return true;
}

void PathRenderer::destroy() {
    destroyBuffers();
    if (ctx_) {
        VkDevice dev = ctx_->device();
        if (pipeFillStencil_) vkDestroyPipeline(dev, pipeFillStencil_, nullptr);
        if (pipeStrokeStencil_) vkDestroyPipeline(dev, pipeStrokeStencil_, nullptr);
        if (pipeFillColor_) vkDestroyPipeline(dev, pipeFillColor_, nullptr);
        if (pipeFillErase_) vkDestroyPipeline(dev, pipeFillErase_, nullptr);
        if (pipeStrokeColor_) vkDestroyPipeline(dev, pipeStrokeColor_, nullptr);
        if (layout_) vkDestroyPipelineLayout(dev, layout_, nullptr);
        if (msaaColorView_) vkDestroyImageView(dev, msaaColorView_, nullptr);
        if (msaaColor_) vkDestroyImage(dev, msaaColor_, nullptr);
        if (msaaColorMem_) vkFreeMemory(dev, msaaColorMem_, nullptr);
        if (msaaDepthView_) vkDestroyImageView(dev, msaaDepthView_, nullptr);
        if (msaaDepth_) vkDestroyImage(dev, msaaDepth_, nullptr);
        if (msaaDepthMem_) vkFreeMemory(dev, msaaDepthMem_, nullptr);
    }
    pipeFillStencil_ = pipeStrokeStencil_ = pipeFillColor_ = pipeFillErase_ =
    pipeStrokeColor_ = VK_NULL_HANDLE;
    layout_ = VK_NULL_HANDLE;
    msaaColor_ = VK_NULL_HANDLE; msaaColorMem_ = VK_NULL_HANDLE; msaaColorView_ = VK_NULL_HANDLE;
    msaaDepth_ = VK_NULL_HANDLE; msaaDepthMem_ = VK_NULL_HANDLE; msaaDepthView_ = VK_NULL_HANDLE;
    msaaReady_ = false;
    msaaUsed_ = false;
    ctx_ = nullptr;
}

// Quien destruye el renderizador ya esperó a la GPU (vkDeviceWaitIdle):
// todas las mallas, vivas o retiradas, se liberan aquí.
void PathRenderer::destroyBuffers() {
    for (auto& [key, slot] : meshes_) freeBuf(slot.vb);
    meshes_.clear();
    for (auto& r : retired_) freeBuf(r.vb);
    retired_.clear();
}

void PathRenderer::freeBuf(MeshBuf& vb) {
    if (ctx_) {
        if (vb.buf) vkDestroyBuffer(ctx_->device(), vb.buf, nullptr);
        if (vb.mem) vkFreeMemory(ctx_->device(), vb.mem, nullptr);
    }
    vb = MeshBuf{};
}

void PathRenderer::retire(const MeshBuf& vb) {
    if (vb.buf || vb.mem) retired_.push_back({vb, frame_});
}

void PathRenderer::beginFrame() {
    ++frame_;
    // Lo retirado hace kRetireFrames fotogramas ya no lo usa ninguna GPU.
    size_t keep = 0;
    for (size_t i = 0; i < retired_.size(); ++i) {
        if (retired_[i].frame + kRetireFrames <= frame_) freeBuf(retired_[i].vb);
        else retired_[keep++] = retired_[i];
    }
    retired_.resize(keep);
    // Las mallas que no se dibujan hace tiempo (la capa o la máscara se
    // borraron) se retiran: el mapa no crece con la sesión.
    for (auto it = meshes_.begin(); it != meshes_.end();) {
        if (it->second.lastUsed + kIdleFrames < frame_) {
            retire(it->second.vb);
            it = meshes_.erase(it);
        } else {
            ++it;
        }
    }
}

bool PathRenderer::hasMesh(uint64_t key, uint64_t sig) const {
    auto it = meshes_.find(key);
    return it != meshes_.end() && it->second.sig == sig;
}

bool PathRenderer::createPipelines(const uint32_t* vsSpv, size_t vsSize,
                                   const uint32_t* fsSpv, size_t fsSize) {
    VkDevice dev = ctx_->device();

    // El layout: no hay texturas, solo los push constants (la escala, el
    // desplazamiento y el color).
    // El push constant: el bloque de path.frag/path.vert COMPLETO (8 vec4 =
    // 128 bytes ✓, el tope que Vulkan garantiza; el struct va en path_renderer.h ✓).
    VkPushConstantRange pcr{VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
                            0, sizeof(Push)};
    VkPipelineLayoutCreateInfo lci{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    lci.setLayoutCount = 0;
    lci.pushConstantRangeCount = 1;
    lci.pPushConstantRanges = &pcr;
    if (vkCreatePipelineLayout(dev, &lci, nullptr, &layout_) != VK_SUCCESS) {
        LOGW("PathRenderer: no se pudo crear el layout del pipeline");
        return false;
    }

    VkShaderModuleCreateInfo mci{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
    VkShaderModule vsMod = VK_NULL_HANDLE, fsMod = VK_NULL_HANDLE;
    mci.codeSize = vsSize; mci.pCode = vsSpv;
    if (vkCreateShaderModule(dev, &mci, nullptr, &vsMod) != VK_SUCCESS) {
        LOGW("PathRenderer: no se pudo crear el módulo del vertex shader");
        return false;
    }
    mci.codeSize = fsSize; mci.pCode = fsSpv;
    if (vkCreateShaderModule(dev, &mci, nullptr, &fsMod) != VK_SUCCESS) {
        vkDestroyShaderModule(dev, vsMod, nullptr);
        LOGW("PathRenderer: no se pudo crear el módulo del fragment shader");
        return false;
    }

    VkPipelineShaderStageCreateInfo stages[2]{};
    stages[0].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
    stages[0].module = vsMod;
    stages[0].pName = "main";
    stages[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
    stages[1].module = fsMod;
    stages[1].pName = "main";

    // Los vértices llegan en un búfer (la posición en el espacio del lienzo).
    VkVertexInputBindingDescription bind{};
    bind.binding = 0;
    bind.stride = sizeof(float) * 2;
    bind.inputRate = VK_VERTEX_INPUT_RATE_VERTEX;
    VkVertexInputAttributeDescription attr{};
    attr.location = 0;
    attr.binding = 0;
    attr.format = VK_FORMAT_R32G32_SFLOAT;
    attr.offset = 0;
    VkPipelineVertexInputStateCreateInfo vin{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
    vin.vertexBindingDescriptionCount = 1;
    vin.pVertexBindingDescriptions = &bind;
    vin.vertexAttributeDescriptionCount = 1;
    vin.pVertexAttributeDescriptions = &attr;

    VkPipelineInputAssemblyStateCreateInfo ia{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
    ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;

    VkPipelineViewportStateCreateInfo vp{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
    vp.viewportCount = 1;
    vp.scissorCount = 1;

    VkPipelineRasterizationStateCreateInfo rs{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
    rs.polygonMode = VK_POLYGON_MODE_FILL;
    // Ninguna cara se descarta: la triangulación del relleno puede venir en
    // cualquier orientación, y el trazo son cuadros que se cruzan.
    rs.cullMode = VK_CULL_MODE_NONE;
    rs.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
    rs.lineWidth = 1.f;

    // MSAA 4x: el resolve promedia las muestras y el alfa sale proporcional
    // a la cobertura (borde suave ✓).
    VkPipelineMultisampleStateCreateInfo ms{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
    ms.rasterizationSamples = VK_SAMPLE_COUNT_4_BIT;

    // La mezcla: "over" con alfa premultiplicado (como todo el compositor).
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

    VkPipelineColorBlendAttachmentState noColor = blend;
    noColor.colorWriteMask = 0;   // el pase de stencil no pinta color

    VkPipelineDepthStencilStateCreateInfo ds{VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
    ds.maxDepthBounds = 1.f;
    ds.minDepthBounds = 0.f;
    ds.stencilTestEnable = VK_TRUE;
    // No hay adjunto de profundidad: el test de profundidad va apagado
    // (Vulkan lo exige si el pipeline no tieneDepthAttachment).
    ds.depthTestEnable = VK_FALSE;
    ds.depthWriteEnable = VK_FALSE;
    ds.depthCompareOp = VK_COMPARE_OP_ALWAYS;

    VkDynamicState dynStates[] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo dyn{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
    dyn.dynamicStateCount = 2;
    dyn.pDynamicStates = dynStates;

    VkPipelineRenderingCreateInfo rendering{VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO};
    rendering.colorAttachmentCount = 1;
    rendering.pColorAttachmentFormats = &colorFormat_;
    rendering.stencilAttachmentFormat = stencilFormat_;
    // Con un formato combinado, la profundidad va en el mismo adjunto.
    rendering.depthAttachmentFormat = combinedStencil_ ? stencilFormat_ : VK_FORMAT_UNDEFINED;

    // Los cuatro pipelines. Se construyen con un lambda para no repetir el
    // mismo bloque cuatro veces.
    auto build = [&](VkPipelineColorBlendAttachmentState colorAtt,
                     VkCompareOp compareOp, uint8_t compareMask, uint8_t writeMask,
                     VkStencilOp passOp, uint32_t passRef) -> VkPipeline {
        // El stencil: la comparación decide si el fragmento pasa; la
        // operación de "pass" es la que escribe el bit.
        //
        // OJO con el ORDEN de los campos de VkStencilOpState: es
        // failOp, passOp, depthFailOp, compareOp... (el depthFailOp va en
        // segundo lugar, no en el tercero). Con el orden equivocado el
        // compareOp se colaba en la operación y el stencil no escribía
        // NADA: el camino salía invisible sin ningún error.
        ds.front = {VK_STENCIL_OP_KEEP, passOp, VK_STENCIL_OP_KEEP, compareOp,
                    compareMask, writeMask, passRef};
        ds.back = ds.front;

        VkPipelineColorBlendStateCreateInfo cb{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
        cb.attachmentCount = 1;
        cb.pAttachments = &colorAtt;

        VkGraphicsPipelineCreateInfo pci{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
        pci.pNext = &rendering;
        pci.stageCount = 2;
        pci.pStages = stages;
        pci.pVertexInputState = &vin;
        pci.pInputAssemblyState = &ia;
        pci.pViewportState = &vp;
        pci.pRasterizationState = &rs;
        pci.pMultisampleState = &ms;
        pci.pDepthStencilState = &ds;
        pci.pColorBlendState = &cb;
        pci.pDynamicState = &dyn;
        pci.layout = layout_;
        VkPipeline pipe = VK_NULL_HANDLE;
        if (vkCreateGraphicsPipelines(dev, VK_NULL_HANDLE, 1, &pci, nullptr, &pipe) != VK_SUCCESS) {
            LOGW("PathRenderer: no se pudo crear un pipeline del camino");
            return VK_NULL_HANDLE;
        }
        return pipe;
    };

    // 1) El stencil del RELLENO: se INVIERTE (dentro = 1, fuera = 0). Los
    //    triángulos del relleno no se solapan (la triangulación tesela el
    //    interior), así que invertir da la cobertura exacta.
    //
    //    OJO con la REFERENCIA y la máscara de escritura: el resultado de la
    //    operación se ESCRIBE enmascarado bit a bit, así que la referencia
    //    tiene que llevar el bit en su sitio (no vale un "1": con la
    //    máscara 0x04, un 1 se escribiría como 0 y el stencil no
    //    cambiaría). Con INVERT da igual (el resultado es ~0 = todo a 1),
    //    pero con REPLACE hay que dar el bit.
    pipeFillStencil_ = build(noColor, VK_COMPARE_OP_ALWAYS, 0xFF, kFillBit, VK_STENCIL_OP_INVERT, 0);
    // 2) El stencil del TRAZO: REPLACE con la referencia = el bit → la UNIÓN
    //    de los tramos (donde se cruzan, el bit sigue a 1: el solape NO suma
    //    alfa, que es justo lo que hace falta, porque los remates y las
    //    uniones de un trazo se cruzan a propósito).
    pipeStrokeStencil_ = build(noColor, VK_COMPARE_OP_ALWAYS, 0xFF, kStrokeBit,
                                VK_STENCIL_OP_REPLACE, kStrokeBit);
    // 3) El color del relleno: solo donde el bit del relleno está puesto.
    pipeFillColor_ = build(blend, VK_COMPARE_OP_NOT_EQUAL, kFillBit, 0, VK_STENCIL_OP_KEEP, 0);
    // 4) El color del trazo: solo donde el bit del trazo está puesto.
    pipeStrokeColor_ = build(blend, VK_COMPARE_OP_NOT_EQUAL, kStrokeBit, 0, VK_STENCIL_OP_KEEP, 0);
    // 5) El relleno que BORRA (la resta del grupo ✓): quita la cobertura que
    //    había debajo: out = dst·(1 − src.a) ✓ (composición premultiplicada).
    VkPipelineColorBlendAttachmentState erase = blend;
    erase.srcColorBlendFactor = VK_BLEND_FACTOR_ZERO;
    erase.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    erase.srcAlphaBlendFactor = VK_BLEND_FACTOR_ZERO;
    erase.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    pipeFillErase_ = build(erase, VK_COMPARE_OP_NOT_EQUAL, kFillBit, 0, VK_STENCIL_OP_KEEP, 0);

    vkDestroyShaderModule(dev, vsMod, nullptr);
    vkDestroyShaderModule(dev, fsMod, nullptr);

    return pipeFillStencil_ && pipeStrokeStencil_ && pipeFillColor_ && pipeFillErase_ &&
           pipeStrokeColor_;
}

bool PathRenderer::createImages() {
    VkDevice dev = ctx_->device();

    // El color con 4 muestras: se dibuja aquí y se resuelve al destino.
    VkImageCreateInfo ici{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    ici.imageType = VK_IMAGE_TYPE_2D;
    ici.format = colorFormat_;
    ici.extent = {w_, h_, 1};
    ici.mipLevels = 1;
    ici.arrayLayers = 1;
    ici.samples = VK_SAMPLE_COUNT_4_BIT;
    ici.tiling = VK_IMAGE_TILING_OPTIMAL;
    ici.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
    ici.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    if (vkCreateImage(dev, &ici, nullptr, &msaaColor_) != VK_SUCCESS) return false;
    VkMemoryRequirements req;
    vkGetImageMemoryRequirements(dev, msaaColor_, &req);
    VkMemoryAllocateInfo mai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    mai.allocationSize = req.size;
    mai.memoryTypeIndex = ctx_->findMemoryType(req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    if (mai.memoryTypeIndex == UINT32_MAX) return false;
    if (vkAllocateMemory(dev, &mai, nullptr, &msaaColorMem_) != VK_SUCCESS) return false;
    if (vkBindImageMemory(dev, msaaColor_, msaaColorMem_, 0) != VK_SUCCESS) return false;
    VkImageViewCreateInfo vci{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    vci.image = msaaColor_;
    vci.viewType = VK_IMAGE_VIEW_TYPE_2D;
    vci.format = colorFormat_;
    vci.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    if (vkCreateImageView(dev, &vci, nullptr, &msaaColorView_) != VK_SUCCESS) return false;

    // El stencil (con profundidad, aunque no se use: Vulkan lo pide junto al
    // stencil o no).
    ici.format = stencilFormat_;
    ici.usage = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT;
    if (vkCreateImage(dev, &ici, nullptr, &msaaDepth_) != VK_SUCCESS) return false;
    vkGetImageMemoryRequirements(dev, msaaDepth_, &req);
    mai.allocationSize = req.size;
    mai.memoryTypeIndex = ctx_->findMemoryType(req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    if (mai.memoryTypeIndex == UINT32_MAX) return false;
    if (vkAllocateMemory(dev, &mai, nullptr, &msaaDepthMem_) != VK_SUCCESS) return false;
    if (vkBindImageMemory(dev, msaaDepth_, msaaDepthMem_, 0) != VK_SUCCESS) return false;
    vci.image = msaaDepth_;
    vci.format = stencilFormat_;
    // Con un formato combinado hay que pedir AMBOS aspectos (el spec no
    // admite separarlos sin separateDepthStencilLayouts).
    vci.subresourceRange = {combinedStencil_ ? kDepthStencilAspect : VK_IMAGE_ASPECT_STENCIL_BIT, 0, 1, 0, 1};
    if (vkCreateImageView(dev, &vci, nullptr, &msaaDepthView_) != VK_SUCCESS) return false;
    return true;
}

bool PathRenderer::setMesh(uint64_t key, uint64_t sig, const PathMesh& mesh) {
    if (!ctx_) return false;
    MeshSlot& slot = meshes_[key];
    slot.lastUsed = frame_;
    if (slot.vb.buf && slot.sig == sig) return true;
    // La malla anterior puede estar en un fotograma en vuelo (o en este mismo
    // command buffer, aún sin enviar): se retira, no se destruye.
    retire(slot.vb);
    slot.vb = MeshBuf{};
    slot.sig = sig;
    slot.fillCount = uint32_t(mesh.fill.size());
    slot.strokeCount = uint32_t(mesh.stroke.size());
    const size_t total = mesh.fill.size() + mesh.stroke.size();
    if (total == 0) return true;   // un camino vacío: no hay nada que subir

    const VkDeviceSize bytes = VkDeviceSize(total) * sizeof(PathMeshVertex);
    VkBufferCreateInfo bci{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    bci.size = bytes;
    bci.usage = VK_BUFFER_USAGE_VERTEX_BUFFER_BIT;
    bci.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    MeshBuf vb;
    auto fail = [&] { freeBuf(vb); slot.fillCount = slot.strokeCount = 0; slot.sig = 0; return false; };
    if (vkCreateBuffer(ctx_->device(), &bci, nullptr, &vb.buf) != VK_SUCCESS) return fail();
    VkMemoryRequirements req;
    vkGetBufferMemoryRequirements(ctx_->device(), vb.buf, &req);
    VkMemoryAllocateInfo mai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    mai.allocationSize = req.size;
    // Visible y coherente: la escritura de la CPU está a la vista de la GPU
    // al enviar el command buffer (vkQueueSubmit), sin copia ni barrera.
    mai.memoryTypeIndex = ctx_->findMemoryType(req.memoryTypeBits,
        VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    if (mai.memoryTypeIndex == UINT32_MAX) return fail();
    if (vkAllocateMemory(ctx_->device(), &mai, nullptr, &vb.mem) != VK_SUCCESS) return fail();
    if (vkBindBufferMemory(ctx_->device(), vb.buf, vb.mem, 0) != VK_SUCCESS) return fail();
    void* mapped = nullptr;
    if (vkMapMemory(ctx_->device(), vb.mem, 0, bytes, 0, &mapped) != VK_SUCCESS) return fail();
    std::memcpy(mapped, mesh.fill.data(), mesh.fill.size() * sizeof(PathMeshVertex));
    std::memcpy(static_cast<PathMeshVertex*>(mapped) + mesh.fill.size(), mesh.stroke.data(),
                mesh.stroke.size() * sizeof(PathMeshVertex));
    vkUnmapMemory(ctx_->device(), vb.mem);
    slot.vb = vb;
    return true;
}

bool PathRenderer::draw(VkCommandBuffer cmd, uint64_t key, GpuImage& target,
                        const float fill[4], const float stroke[4], float strokeWidth,
                        const Gradient* fillGrad, const Gradient* strokeGrad,
                        DrawMerge merge, bool blendOver, bool keepContent) {
    if (!ready() || !target.image) return false;
    auto it = meshes_.find(key);
    if (it == meshes_.end()) return false;
    MeshSlot& slot = it->second;
    slot.lastUsed = frame_;
    const uint32_t fillCount_ = slot.fillCount, strokeCount_ = slot.strokeCount;
    const VkBuffer vbuf_ = slot.vb.buf;
    const bool wantFill = fill && fill[3] > 0.f && fillCount_ > 0;
    const bool wantStroke = stroke && stroke[3] > 0.f && strokeCount_ > 0 && strokeWidth > 0.f;
    if (!wantFill && !wantStroke) return false;

    // El lienzo: el color con MSAA (que se resuelve al destino) y el stencil.
    VkRenderingAttachmentInfo colorAtt{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
    colorAtt.imageView = msaaColorView_;
    colorAtt.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    // Con CLEAR el lienzo se borra (un camino suelto ✓); con LOAD el camino
    // se mezcla encima de lo que ya había (las partes de un grupo ✓).
    colorAtt.loadOp = blendOver ? VK_ATTACHMENT_LOAD_OP_LOAD : VK_ATTACHMENT_LOAD_OP_CLEAR;
    // Con DONT_CARE el contenido del lienzo con MSAA se descarta al terminar
    // el pase: el siguiente dibujo que lo mezcle se encontraría un lienzo
    // indefinido ✗. Con STORE se conserva ✓ (lo necesita el grupo de formas ✓).
    colorAtt.storeOp = keepContent ? VK_ATTACHMENT_STORE_OP_STORE
                                    : VK_ATTACHMENT_STORE_OP_DONT_CARE;
    colorAtt.clearValue.color = {{0.f, 0.f, 0.f, 0.f}};
    // El resolve: el color con MSAA se promedia al destino (por eso el
    // borde sale con la cobertura justo).
    //
    // El resolveMode es OBLIGATORIO: con su valor por defecto (NONE) el spec
    // ignora el resolveImageView y el destino no recibe nada. MoltenVK
    // resolvía igual (por eso en Apple funcionaba); el driver de AMD en
    // Windows cumple el spec y el camino salía con 0 píxeles, sin un solo
    // aviso de validación (NONE es un valor legal).
    colorAtt.resolveMode = VK_RESOLVE_MODE_AVERAGE_BIT;
    colorAtt.resolveImageView = target.view;
    colorAtt.resolveImageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;

    VkRenderingAttachmentInfo depthAtt{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
    depthAtt.imageView = msaaDepthView_;
    // El layout va con el formato: STENCIL_ATTACHMENT_OPTIMAL solo describe
    // el aspecto de stencil; un formato combinado (D32S8, D24S8...) se usa
    // con sus dos aspectos y exige DEPTH_STENCIL_ATTACHMENT_OPTIMAL (si no,
    // la validación lo rechaza en las GPU que no ofrecen S8_UINT).
    const VkImageLayout stencilLayout = combinedStencil_
        ? VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL
        : VK_IMAGE_LAYOUT_STENCIL_ATTACHMENT_OPTIMAL;
    depthAtt.imageLayout = stencilLayout;
    // En este Vulkan (1.1 + el dynamic rendering de KHR) el stencil usa las
    // mismas operaciones de carga y guardado que el color: se borra (CLEAR)
    // para empezar de cero en cada dibujo.
    depthAtt.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
    depthAtt.storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;

    VkRenderingInfo ri{VK_STRUCTURE_TYPE_RENDERING_INFO};
    ri.renderArea = {{0, 0}, {w_, h_}};
    ri.layerCount = 1;
    ri.colorAttachmentCount = 1;
    ri.pColorAttachments = &colorAtt;
    ri.pStencilAttachment = &depthAtt;
    if (combinedStencil_) ri.pDepthAttachment = &depthAtt;

    // El push constant: la escala (del espacio del lienzo al NDC), el
    // desplazamiento, el color y el degradado (8 vec4 = 128 bytes ✓).
    //
    // El DEGRADADO que se empuja por pase es el de ESE pase (el relleno o el
    // trazo ✓); el alfa global del degradado es el alfa del color del pase
    // (un degradado con el alfa del draw a cero no pinta nada ✓).
    Push push{};
    push.frame[0] = 2.f / float(w_);
    push.frame[1] = -2.f / float(h_);

    // Los attachments con MSAA: la primera vez se ponen en su layout (después
    // se quedan: el pase los borra igual con el CLEAR).
    if (!msaaReady_) {
        VkImageMemoryBarrier2 b[2]{};
        b[0].sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2;
        b[0].srcStageMask = VK_PIPELINE_STAGE_2_NONE;
        b[0].srcAccessMask = VK_ACCESS_2_NONE;
        b[0].dstStageMask = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT;
        b[0].dstAccessMask = VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT;
        b[0].oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        b[0].newLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        b[0].image = msaaColor_;
        b[0].subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        b[1] = b[0];
        b[1].dstStageMask = VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT;
        b[1].dstAccessMask = VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
        b[1].oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        b[1].newLayout = stencilLayout;
        b[1].image = msaaDepth_;
        b[1].subresourceRange = {combinedStencil_ ? kDepthStencilAspect : VK_IMAGE_ASPECT_STENCIL_BIT, 0, 1, 0, 1};
        VkDependencyInfo dep{VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
        dep.imageMemoryBarrierCount = 2;
        dep.pImageMemoryBarriers = b;
        vkCmdPipelineBarrier2(cmd, &dep);
        msaaReady_ = true;
    } else if (msaaUsed_) {
        // Otro dibujo (de esta u otra malla) ya escribió en los mismos
        // attachments con MSAA: su CLEAR no puede adelantarse a esas
        // escrituras (escritura tras escritura en la misma imagen).
        VkMemoryBarrier2 mb{VK_STRUCTURE_TYPE_MEMORY_BARRIER_2};
        mb.srcStageMask = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT |
                          VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT;
        mb.srcAccessMask = VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
        mb.dstStageMask = mb.srcStageMask;
        mb.dstAccessMask = VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT |
                           VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT;
        VkDependencyInfo dep{VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
        dep.memoryBarrierCount = 1;
        dep.pMemoryBarriers = &mb;
        vkCmdPipelineBarrier2(cmd, &dep);
    }
    msaaUsed_ = true;
    // El destino es el resolve: tiene que estar en COLOR_ATTACHMENT durante
    // el pase (y en lectura al final, para que lo puedan samplear).
    target.transition(cmd, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);

    vkCmdBeginRendering(cmd, &ri);
    VkViewport vp{0, 0, float(w_), float(h_), 0.f, 1.f};
    vkCmdSetViewport(cmd, 0, 1, &vp);
    VkRect2D sc{{0, 0}, {w_, h_}};
    vkCmdSetScissor(cmd, 0, 1, &sc);
    if (vbuf_) {
        const VkDeviceSize zero = 0;
        vkCmdBindVertexBuffers(cmd, 0, 1, &vbuf_, &zero);
    }

    // El push por pase: el color ESE pase (el degradado lleva su propio alfa
    // global, que es el alfa del color del pase ✓).
    auto pushPass = [&](const float c[4], const Gradient* grad) {
        // El color PLANO va en el hueco de la primera parada (x = su alfa,
        // yzw = su rgb premultiplicado ✓). Con degradado, ese hueco lo ocupa
        // la primera parada ✓ (y el plano no se mira ✓) — por eso el color
        // plano se escribe ANTES de empaquetar el degradado ✓.
        push.stops[0][0] = c[3];
        push.stops[0][1] = c[0];
        push.stops[0][2] = c[1];
        push.stops[0][3] = c[2];
        packGradient(push, grad, c[3]);
        vkCmdPushConstants(cmd, layout_, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
                           0, sizeof(push), &push);
    };

    // 1) El stencil del relleno.
    if (wantFill) {
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeFillStencil_);
        pushPass(fill, fillGrad);
        vkCmdDraw(cmd, fillCount_, 1, 0, 0);
    }
    // 2) El stencil del trazo (la unión de sus tramos).
    if (wantStroke) {
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeStrokeStencil_);
        pushPass(stroke, strokeGrad);
        vkCmdDraw(cmd, strokeCount_, 1, fillCount_, 0);
    }
    // 3) El color del relleno: el pipeline lleva la composición del relleno
    //    (encima, borrar o intersecar ✓).
    if (wantFill) {
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, fillPipe(merge));
        pushPass(fill, fillGrad);
        vkCmdDraw(cmd, fillCount_, 1, 0, 0);
    }
    // 4) El color del trazo (encima del relleno).
    if (wantStroke) {
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeStrokeColor_);
        pushPass(stroke, strokeGrad);
        vkCmdDraw(cmd, strokeCount_, 1, fillCount_, 0);
    }
    vkCmdEndRendering(cmd);

    // El destino se resuelve al final: hay que ponerlo en el layout de
    // lectura para que lo puedan samplear.
    target.transition(cmd, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    return true;
}

// El degradado, en el bloque push: el tipo, los puntos y hasta kMaxGradientStops
// paradas (ordenadas por posición: el shader busca el tramo ✓). Sin degradado
// (o de tipo None), el bloque queda en "plano" ✓.
void PathRenderer::packGradient(Push& push, const Gradient* g, float globalAlpha) {
    push.gmode[0] = 0.f; push.gmode[1] = 0.f; push.gmode[2] = 0.f; push.gmode[3] = 0.f;
    // Las paradas 1..3 se vacían ✓; la 0 la pone quien empuja el color plano
    // (o la primera parada, si hay degradado ✓).
    for (int i = 1; i < kMaxGradientStops; ++i) {
        push.stops[i][0] = 0.f; push.stops[i][1] = 0.f;
        push.stops[i][2] = 0.f; push.stops[i][3] = 0.f;
        push.stopAlpha[i] = 0.f;
    }
    if (!g || g->kind == Gradient::Kind::None) return;
    push.gmode[0] = g->kind == Gradient::Kind::Linear ? 1.f : 2.f;
    push.grad[0] = g->x0; push.grad[1] = g->y0;
    push.grad[2] = g->x1; push.grad[3] = g->y1;
    // Las paradas, ordenadas por posición (el shader busca el último tramo
    // con posición ≤ t ✓): n ≤ kMaxGradientStops, así que es una ordenación
    // mínima, sin reservas (las paradas van a la pila ✓).
    GradientStop sorted[kMaxGradientStops];
    int n = 0;
    for (const GradientStop& st : g->stops) {
        if (n >= kMaxGradientStops) break;   // el editor y el importador ya acotan ✓
        int at = n;
        while (at > 0 && sorted[at - 1].pos > st.pos) { sorted[at] = sorted[at - 1]; --at; }
        sorted[at] = st;
        ++n;
    }
    if (n == 0) return;   // un degradado sin paradas: se queda en color plano (invariante: no ocurre ✓)
    for (int i = 0; i < kMaxGradientStops; ++i) {
        if (i >= n) break;
        push.stops[i][0] = std::clamp(sorted[i].pos, 0.f, 1.f);
        push.stops[i][1] = sorted[i].color[0];
        push.stops[i][2] = sorted[i].color[1];
        push.stops[i][3] = sorted[i].color[2];
        push.stopAlpha[i] = std::clamp(sorted[i].color[3], 0.f, 1.f);
    }
    push.gmode[1] = float(n);
    push.gmode[2] = std::clamp(globalAlpha, 0.f, 1.f);
}

// El pipeline del color del RELLENO, según cómo se compone con lo que hay
// debajo (DrawMerge ✓).
VkPipeline PathRenderer::fillPipe(DrawMerge merge) const {
    return merge == DrawMerge::Erase ? pipeFillErase_ : pipeFillColor_;
}

} // namespace dcore
