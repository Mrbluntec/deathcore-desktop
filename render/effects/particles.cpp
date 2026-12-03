// ESCRITORIO · El efecto de PARTÍCULAS (fase 6, primera rebanada).
//
// La simulación vive en el NÚCLEO (core/effects/particles.h) como función
// pura del instante: este archivo solo la pinta. Cada fotograma:
//   1. simula(t) en la CPU y escribe las partículas al SSBO mapeado;
//   2. copia la capa tal cual (fallbackCopy: el fondo del efecto);
//   3. dibuja un quad por partícula ENCIMA, con mezcla premultiplicada.
//
// POR QUÉ ESTA CLASE NO USA GpuEffectNode::init():
//   el DSL de init() solo crea combined samplers (binding 0 = inputTex);
//   las partículas necesitan un STORAGE BUFFER en la etapa de VÉRTICE.
//   El pipeline/layout/DSL se montan aquí y el programa va al MISMO caché
//   compartido de GpuEffectNode (clave "particles#formato"), así que su
//   ciclo de vida lo gobierna el destroySharedPrograms() de siempre.
//
// El buffer de partículas es POR INSTANCIA (cada clone() nace sin buffer y
// lo pide con pereza en su primer draw). Visor y exportación pueden
// compartir la MISMA instancia (la foto COW de la línea de tiempo), pero
// GpuGate serializa el fotograma entero por hilo y la simulación no guarda
// estado entre fotogramas: sin carrera.
#include "catalog.h"
#include "../vk/effect_node.h"
#include "../vk/pipeline_util.h"
#include "../../core/effects/particles.h"
#include <cstring>
#include <mutex>

namespace dcore {
namespace {

// Tope del cielo y del buffer de GPU (48 B por partícula, 12 floats).
constexpr uint32_t kMaxParticles = 4096;
constexpr VkDeviceSize kBufferSize = VkDeviceSize(kMaxParticles) * 48;

class ParticlesEffect : public GpuEffectNode {
public:
    explicit ParticlesEffect(VulkanContext& ctx) {
        // Parámetros: Property<float> por nombre (clon y serialización
        // genéricos ✓). El color va por canal, como en todo el catálogo.
        addParam("rate", &rate_);           // partículas por segundo
        addParam("life", &life_);           // vida media, s
        addParam("lifeVar", &lifeVar_);
        addParam("speed", &speed_);         // px/s
        addParam("speedVar", &speedVar_);
        addParam("angle", &angle_);         // grados; -90 = hacia arriba
        addParam("spread", &spread_);       // grados (cono completo)
        addParam("gravity", &gravity_);     // px/s² hacia abajo
        addParam("drag", &drag_);           // 1/s
        addParam("jitter", &jitter_);       // px de dispersión del emisor
        addParam("size", &size_);           // px
        addParam("sizeVar", &sizeVar_);
        addParam("turbulence", &turbulence_);         // px
        addParam("turbulenceScale", &turbulenceScale_);
        addParam("emitX", &emitX_);         // emisor, normalizado 0..1
        addParam("emitY", &emitY_);
        addParam("red", &red_);
        addParam("green", &green_);
        addParam("blue", &blue_);
        addParam("opacity", &opacity_);
        addParam("shape", &shape_);
        addParam("inheritColor", &inheritColor_);
        addParam("seed", &seed_);

        // El programa, al caché compartido (una compilación por formato).
        // El cerrojo: el mismo que usa init() — la consulta y la primera
        // compilación van juntas (hilos del motor y de la cola de export).
        static std::mutex mtx;
        std::lock_guard lk(mtx);
        auto& cache = programCache();
        const std::string key = std::string("particles#") + std::to_string(int(ctx.workspaceFormat));
        auto it = cache.find(key);
        if (it == cache.end()) {
            GpuProgram prog;
            prog.pushSize = 32;   // 2 vec4: meta + tinte

            const auto vs = loadSpv(assetManager(), "shaders/particles.vert.spv");
            const auto fs = loadSpv(assetManager(), "shaders/particles.frag.spv");
            if (vs.empty() || fs.empty()) return;   // falla SILENCIOSA: isValid() dirá false

            VkDescriptorSetLayoutBinding bindings[2]{};
            bindings[0].binding = 0;
            bindings[0].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
            bindings[0].descriptorCount = 1;
            bindings[0].stageFlags = VK_SHADER_STAGE_VERTEX_BIT;
            bindings[1].binding = 1;
            bindings[1].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
            bindings[1].descriptorCount = 1;
            bindings[1].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
            VkDescriptorSetLayoutCreateInfo dci{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
            dci.bindingCount = 2;
            dci.pBindings = bindings;
            if (vkCreateDescriptorSetLayout(ctx.device(), &dci, nullptr, &prog.dsl) != VK_SUCCESS) return;

            VkSamplerCreateInfo sci{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
            sci.magFilter = sci.minFilter = VK_FILTER_LINEAR;
            sci.addressModeU = sci.addressModeV = sci.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
            sci.maxLod = 1.f;
            if (vkCreateSampler(ctx.device(), &sci, nullptr, &prog.sampler) != VK_SUCCESS) {
                vkDestroyDescriptorSetLayout(ctx.device(), prog.dsl, nullptr);
                return;
            }

            // Push en VÉRTICE (el lienzo + forma) y FRAGMENTO (forma/herencia/tinte):
            // un solo bloque, igual en los dos shaders.
            VkPushConstantRange pcr{VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, 32};
            VkPipelineLayoutCreateInfo lci{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
            lci.setLayoutCount = 1;
            lci.pSetLayouts = &prog.dsl;
            lci.pushConstantRangeCount = 1;
            lci.pPushConstantRanges = &pcr;
            if (vkCreatePipelineLayout(ctx.device(), &lci, nullptr, &prog.layout) != VK_SUCCESS) {
                vkDestroySampler(ctx.device(), prog.sampler, nullptr);
                vkDestroyDescriptorSetLayout(ctx.device(), prog.dsl, nullptr);
                return;
            }

            // Mezcla PREMULTIPLICADA over: el sprite sale premultiplicado del
            // fragmento (rgb·a) → src ONE, dst ONE_MINUS_SRC_ALPHA.
            VkPipelineColorBlendAttachmentState blend{};
            blend.blendEnable = VK_TRUE;
            blend.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
                                   VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
            blend.colorBlendOp = VK_BLEND_OP_ADD;
            blend.alphaBlendOp = VK_BLEND_OP_ADD;
            blend.srcColorBlendFactor = VK_BLEND_FACTOR_ONE;
            blend.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
            blend.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
            blend.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;

            prog.pipeline = buildFullscreenPipeline(ctx, vs.data(), vs.size() * 4,
                                                    fs.data(), fs.size() * 4,
                                                    prog.layout, ctx.workspaceFormat, &blend);
            if (!prog.pipeline) {
                vkDestroySampler(ctx.device(), prog.sampler, nullptr);
                vkDestroyPipelineLayout(ctx.device(), prog.layout, nullptr);
                vkDestroyDescriptorSetLayout(ctx.device(), prog.dsl, nullptr);
                return;
            }
            it = cache.emplace(key, prog).first;
        }
        prog_ = &it->second;   // puntero estable (node-based ✓)
        ctx_ = &ctx;
    }

    ~ParticlesEffect() override {
        // Solo lo POR INSTANCIA: el programa es compartido (destroySharedPrograms).
        destroyBuffer();
    }

    bool isValid() const override {
        return prog_ != nullptr && prog_->pipeline != VK_NULL_HANDLE;
    }

    void applyWithContext(VkCommandBuffer cmd, GpuImage& in, GpuImage& out,
                          DescriptorPool& pool, TimeUs t,
                          const FrameContext& fc) override {
        if (!isValid()) { fallbackCopy(cmd, in, out); return; }
        if (!ensureBuffer()) { fallbackCopy(cmd, in, out); return; }

        // ── 1. Simular (núcleo, función pura del tiempo local del clip) ───
        particles::Params p;
        p.rate = rate_.evaluate(t);
        p.life = life_.evaluate(t);
        p.lifeVar = lifeVar_.evaluate(t);
        p.speed = speed_.evaluate(t);
        p.speedVar = speedVar_.evaluate(t);
        p.angle = angle_.evaluate(t);
        p.spread = spread_.evaluate(t);
        p.gravity = gravity_.evaluate(t);
        p.drag = drag_.evaluate(t);
        p.jitter = jitter_.evaluate(t);
        p.size = size_.evaluate(t);
        p.sizeVar = sizeVar_.evaluate(t);
        p.turbulence = turbulence_.evaluate(t);
        p.turbulenceScale = turbulenceScale_.evaluate(t);
        p.emitX = emitX_.evaluate(t);
        p.emitY = emitY_.evaluate(t);
        p.width = float(out.width);
        p.height = float(out.height);
        p.maxCount = kMaxParticles;
        p.seed = uint32_t(seed_.evaluate(t));
        const TimeUs localUs = std::max<TimeUs>(0, t - fc.clipStartUs);
        const size_t n = particles::simulate(p, double(localUs) / 1e6,
                                             static_cast<particles::Particle*>(mapped_), kMaxParticles);

        // ── 2. La base: la capa tal cual (la copia de emergencia, blit) ────
        fallbackCopy(cmd, in, out);
        if (n == 0) { out.transition(cmd, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL); return; }

        VkDescriptorSet set = pool.alloc(prog_->dsl);
        if (set == VK_NULL_HANDLE) { out.transition(cmd, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL); return; }
        in.transition(cmd, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);

        VkDescriptorBufferInfo bi{buf_, 0, VK_WHOLE_SIZE};
        VkDescriptorImageInfo ii{prog_->sampler, in.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        VkWriteDescriptorSet w[2]{};
        w[0].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        w[0].dstSet = set;
        w[0].dstBinding = 0;
        w[0].descriptorCount = 1;
        w[0].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        w[0].pBufferInfo = &bi;
        w[1].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        w[1].dstSet = set;
        w[1].dstBinding = 1;
        w[1].descriptorCount = 1;
        w[1].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        w[1].pImageInfo = &ii;
        vkUpdateDescriptorSets(ctx_->device(), 2, w, 0, nullptr);

        // ── 3. Los sprites encima, premultiplicados ────────────────────────
        out.transition(cmd, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, prog_->pipeline);
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, prog_->layout,
                                0, 1, &set, 0, nullptr);
        const float meta[4] = {float(out.width), float(out.height), shape_.evaluate(t), inheritColor_.evaluate(t)};
        const float tint[4] = {red_.evaluate(t), green_.evaluate(t), blue_.evaluate(t), opacity_.evaluate(t)};
        vkCmdPushConstants(cmd, prog_->layout,
                           VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
                           0, 32, meta);
        vkCmdPushConstants(cmd, prog_->layout,
                           VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
                           16, 16, tint);
        VkRenderingAttachmentInfo att{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
        att.imageView = out.view;
        att.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        att.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;      // los sprites van ENCIMA
        att.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        // SIN helper que devuelva el struct por valor: pColorAttachments
        // apunta al attachment local, y un retorno por valor lo dejaría
        // colgando (el primer draw lo destapó con la validación activa).
        VkRenderingInfo ri{VK_STRUCTURE_TYPE_RENDERING_INFO};
        ri.renderArea = {{0, 0}, {out.width, out.height}};
        ri.layerCount = 1;
        ri.colorAttachmentCount = 1;
        ri.pColorAttachments = &att;
        vkCmdBeginRendering(cmd, &ri);
        VkViewport vp{0, 0, float(out.width), float(out.height), 0.f, 1.f};
        vkCmdSetViewport(cmd, 0, 1, &vp);
        VkRect2D sc{{0, 0}, {out.width, out.height}};
        vkCmdSetScissor(cmd, 0, 1, &sc);
        vkCmdDraw(cmd, 6, uint32_t(n), 0, 0);   // 6 vértices × n instancias
        vkCmdEndRendering(cmd);
    }
    // El dibujante llama applyWithContext (frame_renderer ✓); apply() queda
    // para caminos internos: mismo trabajo con un contexto mínimo.
    void apply(VkCommandBuffer cmd, GpuImage& in, GpuImage& out,
               DescriptorPool& pool, TimeUs t) override {
        FrameContext fc;
        fc.timelineUs = t;
        fc.width = out.width;
        fc.height = out.height;
        applyWithContext(cmd, in, out, pool, t, fc);
    }

    // Sin push de parámetros: el tinte viaja en push constants propios
    // (escrito a mano en applyWithContext) y la simulación lee las
    // Property<float> directamente. fillParams queda vacío a propósito.
    void fillParams(TimeUs /*t*/, void* /*outBlock*/) override {}

private:
    // Buffer POR INSTANCIA, host-visible y persistente: la CPU escribe cada
    // fotograma y el vertex shader lee; HOST_COHERENT evita el flush manual.
    bool ensureBuffer() {
        if (buf_ != VK_NULL_HANDLE) return true;
        if (!ctx_) return false;
        VkBufferCreateInfo bci{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
        bci.size = kBufferSize;
        bci.usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;
        bci.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
        if (vkCreateBuffer(ctx_->device(), &bci, nullptr, &buf_) != VK_SUCCESS) return false;
        VkMemoryRequirements req;
        vkGetBufferMemoryRequirements(ctx_->device(), buf_, &req);
        VkMemoryAllocateInfo mai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
        mai.allocationSize = req.size;
        mai.memoryTypeIndex = ctx_->findMemoryType(req.memoryTypeBits,
            VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
        if (mai.memoryTypeIndex == UINT32_MAX ||
            vkAllocateMemory(ctx_->device(), &mai, nullptr, &mem_) != VK_SUCCESS) {
            vkDestroyBuffer(ctx_->device(), buf_, nullptr);
            buf_ = VK_NULL_HANDLE;
            return false;
        }
        if (vkBindBufferMemory(ctx_->device(), buf_, mem_, 0) != VK_SUCCESS ||
            vkMapMemory(ctx_->device(), mem_, 0, kBufferSize, 0, &mapped_) != VK_SUCCESS) {
            destroyBuffer();
            return false;
        }
        return true;
    }
    void destroyBuffer() {
        if (!ctx_) return;
        if (mapped_) { vkUnmapMemory(ctx_->device(), mem_); mapped_ = nullptr; }
        if (buf_) { vkDestroyBuffer(ctx_->device(), buf_, nullptr); buf_ = VK_NULL_HANDLE; }
        if (mem_) { vkFreeMemory(ctx_->device(), mem_, nullptr); mem_ = VK_NULL_HANDLE; }
    }

    Property<float> rate_{60.f}, life_{1.5f}, lifeVar_{0.4f};
    Property<float> speed_{220.f}, speedVar_{0.5f};
    Property<float> angle_{-90.f}, spread_{25.f};
    Property<float> gravity_{120.f}, drag_{0.8f}, jitter_{4.f};
    Property<float> size_{14.f}, sizeVar_{0.5f};
    Property<float> turbulence_{30.f}, turbulenceScale_{1.f};
    Property<float> emitX_{0.5f}, emitY_{0.2f};
    Property<float> red_{1.f}, green_{1.f}, blue_{1.f}, opacity_{1.f};
    Property<float> shape_{0.f}, inheritColor_{0.f};
    Property<float> seed_{1.f};

    VkBuffer buf_ = VK_NULL_HANDLE;
    VkDeviceMemory mem_ = VK_NULL_HANDLE;
    void* mapped_ = nullptr;
};

} // namespace

void registerParticles() {
    EffectRegistry::reg("particles", [](VulkanContext& c) {
        return std::make_unique<ParticlesEffect>(c);
    });
}

} // namespace dcore
