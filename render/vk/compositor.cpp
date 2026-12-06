#include "compositor.h"
#include "pipeline_util.h"
#include <android/log.h>
#include <algorithm>

#define LOGW(...) __android_log_print(ANDROID_LOG_WARN, "DeathCore", __VA_ARGS__)

namespace dcore {

bool Compositor::init(VulkanContext& ctx, VkFormat outFormat,
                      const uint32_t* vsSpv, size_t vsSize,
                      const uint32_t* fsSpv, size_t fsSize,
                      uint32_t width, uint32_t height,
                      const uint32_t* camFsSpv, size_t camFsSize) {
    ctx_ = &ctx;
    outFormat_ = outFormat;
    if (vsSpv && fsSpv) {
        vs_.assign(vsSpv, vsSpv + vsSize / 4);
        fs_.assign(fsSpv, fsSpv + fsSize / 4);
    }
    // El shader de la mezcla en el ESPACIO DE LA CÁMARA ✓ (opcional ✓: sin
    // él, las capas 3D con fusión se dibujan en el espacio de la pantalla ✓).
    if (camFsSpv && camFsSize) camFs_.assign(camFsSpv, camFsSpv + camFsSize / 4);

    // El Z-BUFFER del 3D: la imagen de profundidad del compositor. Sin
    // tamaño (el motor de Android) no hay z-buffer y todo sigue igual.
    if (width > 0 && height > 0) {
        depth_ = GpuImage::create(ctx, width, height, VK_FORMAT_D32_SFLOAT,
                                   VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT |
                                   VK_IMAGE_USAGE_TRANSFER_DST_BIT);
        if (depth_.image) depthFormat_ = VK_FORMAT_D32_SFLOAT;
    }

    VkSamplerCreateInfo sci{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
    sci.magFilter = sci.minFilter = VK_FILTER_LINEAR;
    sci.addressModeU = sci.addressModeV = sci.addressModeW =
        VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    sci.maxLod = 1.f;
    if (vkCreateSampler(ctx.device(), &sci, nullptr, &regularSampler_) != VK_SUCCESS)
        return false;

    programFor(regularSampler_); // progra pre-caliente para RGBA8
    return true;
}

Compositor::Program& Compositor::programFor(VkSampler sampler) {
    auto it = programs_.find(sampler);
    if (it != programs_.end()) return it->second;

    // Se construye en local y se inserta SOLO si todo el grafo (dsl, layout,
    // pipelines) queda completo: antes se insertaba la entrada y, ante un
    // fallo a mitad, el Programa roto quedaba cacheado para siempre y los
    // frames posteriores bindeaban un pipeline null (crash/garbage).
    Program p;
    VkDescriptorSetLayoutBinding b{};
    b.binding = 0;
    b.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    b.descriptorCount = 1;
    b.stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    // sampler INMUTABLE: requerido para imágenes AHB externas + conversión ycbcr
    b.pImmutableSamplers = &sampler;
    VkDescriptorSetLayoutCreateInfo dci{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    dci.bindingCount = 1;
    dci.pBindings = &b;
    if (vkCreateDescriptorSetLayout(ctx_->device(), &dci, nullptr, &p.dsl) != VK_SUCCESS) {
        LOGW("Compositor: createDescriptorSetLayout falló — capa omitida");
        return nullProgram_;
    }

    // push: transform en vertex, opacity en fragment
    VkPushConstantRange pcr{VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
                            0, sizeof(Push)};
    VkPipelineLayoutCreateInfo lci{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    lci.setLayoutCount = 1;
    lci.pSetLayouts = &p.dsl;
    lci.pushConstantRangeCount = 1;
    lci.pPushConstantRanges = &pcr;
    if (vkCreatePipelineLayout(ctx_->device(), &lci, nullptr, &p.layout) != VK_SUCCESS) {
        LOGW("Compositor: createPipelineLayout falló — capa omitida");
        vkDestroyDescriptorSetLayout(ctx_->device(), p.dsl, nullptr);
        return nullProgram_;
    }

    // Solo se construyen los pipelines que hacen falta:
    //   · los modos con mezcla NATIVA de Vulkan (Normal, Sumar, Multiplicar,
    //     Pantalla, Oscurecer, Aclarar) con su propia mezcla;
    //   · los que la extensión avanzada cubre (Superponer..Exclusión) SOLO si
    //     el device la expone con el bit coherente.
    // El resto (los 32 modos de After Effects menos estos) se resuelven por
    // shader: el compositor no los necesita y construirlos todos multiplicaba
    // el trabajo de arranque sin uso.
    const bool advanced = ctx_->advancedBlendSupported();
    for (uint32_t m = 0; m < uint32_t(BlendMode::COUNT); ++m) {
        bool isAdvanced = false;
        VkPipelineColorBlendAttachmentState att{};
        if (!blendModeIsNative(m)) {
            if (!advanced) continue;    // lo resuelve el shader
            att = blendAttachment(m, &isAdvanced);
            if (!isAdvanced) continue;  // la extensión no cubre este modo
        } else {
            att = blendAttachment(m, &isAdvanced);
        }
        p.pipes[m] = buildFullscreenPipeline(*ctx_, vs_.data(), vs_.size() * 4,
                                             fs_.data(), fs_.size() * 4,
                                             p.layout, outFormat_, &att, isAdvanced,
                                             depthFormat_, false);
        if (!p.pipes[m]) {
            LOGW("Compositor: pipeline %u falló — capa omitida", m);
            vkDestroyPipelineLayout(ctx_->device(), p.layout, nullptr);
            vkDestroyDescriptorSetLayout(ctx_->device(), p.dsl, nullptr);
            return nullProgram_;
        }
        // El mismo pipeline con la PRUEBA DE PROFUNDIDAD: lo usan las capas
        // 3D, que se descartan donde haya algo más cerca ya dibujado.
        if (depthFormat_ != VK_FORMAT_UNDEFINED) {
            p.depthPipes[m] = buildFullscreenPipeline(*ctx_, vs_.data(), vs_.size() * 4,
                                                       fs_.data(), fs_.size() * 4,
                                                       p.layout, outFormat_, &att, isAdvanced,
                                                       depthFormat_, true);
            if (!p.depthPipes[m]) {
                LOGW("Compositor: pipeline con profundidad %u falló — capa omitida", m);
                vkDestroyPipelineLayout(ctx_->device(), p.layout, nullptr);
                vkDestroyDescriptorSetLayout(ctx_->device(), p.dsl, nullptr);
                return nullProgram_;
            }
            // El MISMO pipeline con el shader de la MEZCLA EN EL ESPACIO DE LA
            // CÁMARA ✓ (la capa 3D con fusión ✓): el fragmento muestrea la
            // capa con la UV de la cámara ✓.
            if (!camFs_.empty()) {
                p.camPipes[m] = buildFullscreenPipeline(*ctx_, vs_.data(), vs_.size() * 4,
                                                        camFs_.data(), camFs_.size() * 4,
                                                        p.layout, outFormat_, &att, isAdvanced,
                                                        depthFormat_, true);
            }
        }
    }
    auto [ins, ok] = programs_.emplace(sampler, std::move(p));
    return ins->second;
}

void Compositor::convert(VkCommandBuffer cmd, VkImageView inView, VkSampler inSampler,
                         uint32_t inW, uint32_t inH,
                         GpuImage& out, DescriptorPool& pool, int32_t rotationDeg) {
    out.transition(cmd, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);

    Program& p = programFor(inSampler);
    if (!p.pipes[uint32_t(BlendMode::Normal)]) return; // programa inválido: omitir
    VkDescriptorSet set = pool.alloc(p.dsl);
    if (set == VK_NULL_HANDLE) return; // pool agotado: omitir esta capa
    VkDescriptorImageInfo ii{inSampler, inView, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    VkWriteDescriptorSet w{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
    w.dstSet = set; w.dstBinding = 0; w.descriptorCount = 1;
    w.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    w.pImageInfo = &ii;
    vkUpdateDescriptorSets(ctx_->device(), 1, &w, 0, nullptr);

    VkRenderingAttachmentInfo att{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
    att.imageView = out.view;
    att.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    att.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;   // bandas transparentes (gratis en GPU de mosaico)
    att.clearValue = {{{0.f, 0.f, 0.f, 0.f}}};
    att.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    VkRenderingInfo ri{VK_STRUCTURE_TYPE_RENDERING_INFO};
    ri.renderArea = {{0, 0}, {out.width, out.height}};
    ri.layerCount = 1;
    ri.colorAttachmentCount = 1;
    ri.pColorAttachments = &att;
    // El z-buffer viaja con la validación (aunque aquí no se pruebe nada:
    // los pipelines declaran el formato de profundidad).
    VkRenderingAttachmentInfo depthAtt{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
    if (depth_.image && out.width == depth_.width && out.height == depth_.height) {
        depthAtt.imageView = depth_.view;
        depthAtt.imageLayout = VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL;
        depthAtt.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
        depthAtt.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        depthAtt.clearValue = {{{1.f, 1.f, 1.f, 1.f}}};
        ri.pDepthAttachment = &depthAtt;
    }

    Push push{}; // identidad + opacity 1 + contain src→out
    push.m[0] = 1.f; push.m[5] = 1.f; push.m[10] = 1.f; push.opacity = 1.f;
    bool swapWH = (rotationDeg == 90 || rotationDeg == 270);
    push.srcSize[0] = float(swapWH ? inH : inW);
    push.srcSize[1] = float(swapWH ? inW : inH);
    push.dstSize[0] = float(out.width); push.dstSize[1] = float(out.height);
    push.rotationDeg = float(rotationDeg);

    vkCmdBeginRendering(cmd, &ri);
    VkViewport vp{0, 0, float(out.width), float(out.height), 0.f, 1.f};
    vkCmdSetViewport(cmd, 0, 1, &vp);
    VkRect2D sc{{0, 0}, {out.width, out.height}};
    vkCmdSetScissor(cmd, 0, 1, &sc);
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, p.pipes[uint32_t(BlendMode::Normal)]);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, p.layout,
                            0, 1, &set, 0, nullptr);
    vkCmdPushConstants(cmd, p.layout,
                       VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
                       0, sizeof(Push), &push);
    vkCmdDraw(cmd, 6, 1, 0, 0);
    vkCmdEndRendering(cmd);
}

void Compositor::composite(VkCommandBuffer cmd, std::span<const LayerInput> layers,
                           GpuImage& target, DescriptorPool& pool, bool clearTarget) {
    if (layers.empty()) {
        if (clearTarget) {
            target.transition(cmd, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
            VkRenderingAttachmentInfo att{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
            att.imageView = target.view;
            att.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
            att.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
            att.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
            att.clearValue = target.image == bgTarget_ ? bgClear_ : VkClearValue{{{0.f, 0.f, 0.f, 0.f}}};
            VkRenderingInfo ri{VK_STRUCTURE_TYPE_RENDERING_INFO};
            ri.renderArea = {{0, 0}, {target.width, target.height}};
            ri.layerCount = 1;
            ri.colorAttachmentCount = 1;
            ri.pColorAttachments = &att;
            vkCmdBeginRendering(cmd, &ri);
            vkCmdEndRendering(cmd);
        }
        return;
    }

    target.transition(cmd, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);

    VkRenderingAttachmentInfo att{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
    att.imageView = target.view;
    att.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    att.loadOp = clearTarget ? VK_ATTACHMENT_LOAD_OP_CLEAR : VK_ATTACHMENT_LOAD_OP_LOAD;
    att.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    // dynamic rendering: el clear value va EN el attachment, no en VkRenderingInfo
    att.clearValue = target.image == bgTarget_ ? bgClear_ : VkClearValue{{{0.f, 0.f, 0.f, 0.f}}};
    VkRenderingInfo ri{VK_STRUCTURE_TYPE_RENDERING_INFO};
    ri.renderArea = {{0, 0}, {target.width, target.height}};
    ri.layerCount = 1;
    ri.colorAttachmentCount = 1;
    ri.pColorAttachments = &att;
    // El Z-BUFFER del 3D: el attachment de profundidad de la validación. Se
    // conserva (LOAD): su contenido es el acumulado del fotograma, que el
    // dibujante pone a 1.0 una vez por fotograma.
    const bool withDepth = depth_.image && target.width == depth_.width &&
                           target.height == depth_.height;
    VkRenderingAttachmentInfo depthAtt{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
    if (withDepth) {
        depth_.transition(cmd, VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL);
        depthAtt.imageView = depth_.view;
        depthAtt.imageLayout = VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL;
        depthAtt.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
        depthAtt.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        depthAtt.clearValue = {{{1.f, 1.f, 1.f, 1.f}}};
        ri.pDepthAttachment = &depthAtt;
    }

    vkCmdBeginRendering(cmd, &ri);
    VkViewport vp{0, 0, float(target.width), float(target.height), 0.f, 1.f};
    vkCmdSetViewport(cmd, 0, 1, &vp);
    VkRect2D sc{{0, 0}, {target.width, target.height}};
    vkCmdSetScissor(cmd, 0, 1, &sc);

    for (const auto& l : layers) {
        if (l.scene3dIdx >= 0) continue;
        Program& p = programFor(l.sampler);
        // La capa 3D se dibuja con el pipeline que PRUEBA la profundidad: su
        // fragmento se descarta si ya hay algo más cerca (el cruce de dos
        // planos 3D). Las 2D van con el pipeline de siempre.
        const bool useDepth = withDepth && l.depthTest;
        if (!p.pipeFor(uint32_t(l.mode), useDepth)) continue; // programa inválido: omitir capa
        VkDescriptorSet set = pool.alloc(p.dsl);
        if (set == VK_NULL_HANDLE) continue; // pool agotado: omitir esta capa
        VkDescriptorImageInfo ii{l.sampler, l.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        VkWriteDescriptorSet w{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
        w.dstSet = set; w.dstBinding = 0; w.descriptorCount = 1;
        w.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        w.pImageInfo = &ii;
        vkUpdateDescriptorSets(ctx_->device(), 1, &w, 0, nullptr);

        // mat3 column-major → std430 (stride 16 por columna)
        Push push{};
        push.m[0] = l.transform.m[0]; push.m[1] = l.transform.m[1]; push.m[2]  = l.transform.m[2];  push.m[3]  = 0.f;
        push.m[4] = l.transform.m[3]; push.m[5] = l.transform.m[4]; push.m[6]  = l.transform.m[5];  push.m[7]  = 0.f;
        push.m[8] = l.transform.m[6]; push.m[9] = l.transform.m[7]; push.m[10] = l.transform.m[8];  push.m[11] = 0.f;
        push.opacity = l.opacity;
        // 90/270: el buffer decodificado viene "acostado" respecto a su
        // orientación visual; para que el contain-fit calcule el aspect ratio
        // correcto hay que pasar las dims YA rotadas (swap w/h). El shader usa
        // rotationDeg aparte para rotar el muestreo UV de vuelta al espacio del
        // buffer real.
        bool swapWH = (l.rotationDeg == 90 || l.rotationDeg == 270);
        push.srcSize[0] = float(swapWH ? l.srcH : l.srcW);
        push.srcSize[1] = float(swapWH ? l.srcW : l.srcH);
        push.dstSize[0] = float(target.width); push.dstSize[1] = float(target.height);
        push.rotationDeg = float(l.rotationDeg);
        push.lightShade = l.lightShade;
        push.lightSpec = l.lightSpec;
        push.filterType = float(l.filterType);
        push.intensity = l.intensity;
        push.isIncoming = float(l.isIncoming);
        push.time = l.time;
        push.depthEnable = useDepth ? 1.f : 0.f;
        push.depthInvD = l.depthInvD;
        push.depthAlpha = l.depthAlpha;
        push.depthBeta = l.depthBeta;
        push.cameraSpace = l.cameraSpace ? 1.f : 0.f;
        push.invZA = l.invZA;
        push.invZB = l.invZB;
        push.invZC = l.invZC;

        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS,
                          p.pipeFor(uint32_t(l.mode), useDepth, l.cameraSpace));
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, p.layout,
                                0, 1, &set, 0, nullptr);
        vkCmdPushConstants(cmd, p.layout,
                           VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
                           0, sizeof(Push), &push);
        vkCmdDraw(cmd, 6, 1, 0, 0); // quad: PiP exige geometría real, no triángulo infinito
    }
    vkCmdEndRendering(cmd);
}

// Pone el z-buffer a 1.0 (lejos): lo llama el dibujante una vez por
// fotograma, antes de componer.
void Compositor::clearDepth(VkCommandBuffer cmd, bool clear) {
    if (!depth_.image) return;
    if (clear) {
        // vkCmdClearDepthStencilImage solo admite TRANSFER_DST_OPTIMAL o GENERAL.
        depth_.transition(cmd, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
        VkClearDepthStencilValue v{};
        v.depth = 1.f;
        v.stencil = 0;
        VkImageSubresourceRange range{VK_IMAGE_ASPECT_DEPTH_BIT, 0, 1, 0, 1};
        vkCmdClearDepthStencilImage(cmd, depth_.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &v, 1, &range);
    }
    depth_.transition(cmd, VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL);
}

void Compositor::releaseProgram(VkSampler sampler) {
    if (!ctx_ || sampler == regularSampler_) return;
    auto it = programs_.find(sampler);
    if (it == programs_.end()) return;
    destroyProgram(it->second);
    programs_.erase(it);
}

void Compositor::destroyProgram(Program& p) {
    if (!ctx_) return;
    for (auto pipe : p.pipes)
        if (pipe) vkDestroyPipeline(ctx_->device(), pipe, nullptr);
    for (auto pipe : p.camPipes)
        if (pipe) vkDestroyPipeline(ctx_->device(), pipe, nullptr);
    for (auto pipe : p.depthPipes)
        if (pipe) vkDestroyPipeline(ctx_->device(), pipe, nullptr);
    if (p.layout) vkDestroyPipelineLayout(ctx_->device(), p.layout, nullptr);
    if (p.dsl) vkDestroyDescriptorSetLayout(ctx_->device(), p.dsl, nullptr);
}

void Compositor::destroy() {
    if (!ctx_) return;
    for (auto& [sampler, p] : programs_) destroyProgram(p);
    programs_.clear();
    depth_.destroy();
    depthFormat_ = VK_FORMAT_UNDEFINED;
    if (regularSampler_) vkDestroySampler(ctx_->device(), regularSampler_, nullptr);
    regularSampler_ = VK_NULL_HANDLE;
    ctx_ = nullptr;
}

} // namespace dcore
