#include "descriptor_pool.h"
#include <android/log.h>

#define LOGW(...) __android_log_print(ANDROID_LOG_WARN, "DeathCore", __VA_ARGS__)

namespace dcore {

bool DescriptorPool::init(VulkanContext& ctx, uint32_t framesInFlight,
                          uint32_t setsPerFrame) {
    ctx_ = &ctx;
    // M16 (auditoría): descriptorCount == setsPerFrame asumía 1 sampler por
    // set. Los efectos con 2 samplers (ej. LUT/mask, ver catalog.cpp)
    // consumen 2 descriptores COMBINED_IMAGE_SAMPLER por set alocado,
    // agotando el pool antes de llegar a setsPerFrame sets reales.
    // maxSets se deja en setsPerFrame (eso sí es "cuántos sets", no
    // descriptores); solo el pool size de descriptores se dobla.
    //
    // Las partículas (fase 6): su DSL lleva UN STORAGE_BUFFER por set (el
    // SSBO del cielo). Sin hueco aquí, vkAllocateDescriptorSets fallaba
    // siempre y el efecto caía a fallbackCopy sin decir por qué.
    VkDescriptorPoolSize sizes[2]{
        {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, setsPerFrame * 2},
        {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, setsPerFrame},
    };
    for (uint32_t i = 0; i < framesInFlight; ++i) {
        VkDescriptorPoolCreateInfo ci{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
        ci.maxSets = setsPerFrame;
        ci.poolSizeCount = 2;
        ci.pPoolSizes = sizes;
        VkDescriptorPool p;
        if (vkCreateDescriptorPool(ctx.device(), &ci, nullptr, &p) != VK_SUCCESS)
            return false;
        pools_.push_back(p);
    }
    return true;
}

void DescriptorPool::beginFrame(uint32_t fif) {
    fif_ = fif % uint32_t(pools_.size());
    // INVARIANTE DE SEGURIDAD (no romper): vkResetDescriptorPool es
    // UB si la GPU aún está leyendo sets de este pool. Es seguro SOLO
    // porque todos los callers serializan frames:
    //  - Export (exporter.cpp): mGpuTimeline->cpuWait(waitValue) por frame
    //    → al llegar acá, el frame que usó este pool (N-2) ya terminó.
    //  - Preview (engine.cpp scrub/render): el engine thread es secuencial
    //    (render N solo ocurre tras present N-1, que esperó frameFence_).
    // Si algún día se agrega frames-in-flight > 1 o threads paralelos
    // sobre descPool_, este reset debe pasar a esperar el fence del frame
    // anterior de ESTE pool (p.ej. vkWaitForFences antes del reset).
    vkResetDescriptorPool(ctx_->device(), pools_[fif_], 0);
}

VkDescriptorSet DescriptorPool::alloc(VkDescriptorSetLayout layout) {
    VkDescriptorSetAllocateInfo ai{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    ai.descriptorPool = pools_[fif_];
    ai.descriptorSetCount = 1;
    ai.pSetLayouts = &layout;
    VkDescriptorSet set = VK_NULL_HANDLE;
    VkResult r = vkAllocateDescriptorSets(ctx_->device(), &ai, &set);
    if (r != VK_SUCCESS) {
        // Pool agotado (256 sets por frame): el caller (Compositor) ya trata
        // VK_NULL_HANDLE omitiendo la capa — nunca alimentar VK_NULL_HANDLE
        // a vkUpdateDescriptorSets (UB previo). El warning es one-shot: si
        // el pool se agota, se repite cada frame mientras dure la condición,
        // y 60+ LOGE/seg inundan el logcat y enmascaran el resto — una sola
        // señal basta para diagnosticar la degradación silenciosa.
        static bool logged = false;
        if (!logged) {
            logged = true;
            LOGW("DescriptorPool: pool agotado (%d) — capa omitida (fallbackCopy); sets/frame insuficientes", int(r));
        }
        return VK_NULL_HANDLE;
    }
    return set;
}

void DescriptorPool::destroy() {
    if (!ctx_) return;
    for (auto p : pools_) vkDestroyDescriptorPool(ctx_->device(), p, nullptr);
    pools_.clear();
    ctx_ = nullptr;
}

} // namespace dcore
