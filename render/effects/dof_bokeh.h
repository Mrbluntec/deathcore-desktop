#pragma once
// ESCRITORIO · Profundidad de campo de una capa 3D en la GPU.
//
// Efecto interno ("dof_bokeh"): lo instancia el dibujante para las capas 3D
// cuando la cámara tiene la profundidad de campo activa. Los coeficientes
// salen de core/timeline/transform_world.h (layerDofPass) y el shader está
// en shaders/dof_bokeh.frag (porte de EffectCraft; ver la atribución en
// licenses/EFFECTCRAFT_FILMCRAFT.md).
#include "../vk/effect_node.h"
#include "../vk/gpu_image.h"
#include "../vk/descriptor_pool.h"
#include "../../core/timeline/transform_world.h"
#include <vulkan/vulkan.h>
#include <algorithm>
#include <cmath>

namespace dcore {

class DofBokehEffect : public GpuEffectNode {
public:
    struct Params {
        float a, b, c, kU, kV, focus, texW, texH, maxR, irisRot;
        int irisSides;
        float padScale;   // la capa ocupa 1/padScale de la imagen (el margen)
    };
    // Tope del radio en (u, v): un cuarto de la capa. Más allá el plano ya es
    // una mancha, y el número de muestras no da para más.
    static constexpr float kMaxRadiusUv = 0.25f;

    static Params paramsFor(const LayerDofPass& d, uint32_t w, uint32_t h, float padScale) {
        return {d.a, d.b, d.c, d.kU, d.kV, d.focus, float(w), float(h), kMaxRadiusUv,
                d.irisRotationRad, d.irisSides, padScale};
    }
    // El radio máximo en (u, v) de la capa, en las cuatro esquinas.
    static float maxRadiusUv(const LayerDofPass& d) {
        float best = 0.f;
        for (int k = 0; k < 4; ++k) {
            const float z = d.a * float(k & 1) + d.b * float(k >> 1) + d.c;
            if (z <= 0.f) return kMaxRadiusUv;
            const float dz = std::fabs(z - d.focus);
            best = std::max(best, std::min(std::max(d.kU, d.kV) * dz, kMaxRadiusUv));
        }
        return best;
    }
    // El margen: con un radio r (en u, v de la capa), la capa se encoge a
    // 1/(1 + 2r) de la imagen, así cabe el desenfoque que se sale del borde.
    static float padScaleFor(const LayerDofPass& d) { return 1.f + 2.f * maxRadiusUv(d); }
    // ¿Hay algo que desenfocar? El radio máximo en píxeles, en las cuatro
    // esquinas (z es lineal: el extremo está en una esquina).
    static float maxRadiusPx(const LayerDofPass& d, uint32_t w, uint32_t h) {
        float best = 0.f;
        for (int k = 0; k < 4; ++k) {
            const float u = float(k & 1), v = float(k >> 1);
            const float z = d.a * u + d.b * v + d.c;
            if (z <= 0.f) return kMaxRadiusUv * float(std::max(w, h));
            const float dz = std::fabs(z - d.focus);
            best = std::max(best, std::max(std::min(d.kU * dz, kMaxRadiusUv) * float(w),
                                           std::min(d.kV * dz, kMaxRadiusUv) * float(h)));
        }
        return best;
    }

    explicit DofBokehEffect(VulkanContext& ctx);
    void setParams(const Params& p) { params_ = p; }
    void fillParams(TimeUs, void* out) override { *static_cast<Params*>(out) = params_; }
    void apply(VkCommandBuffer cmd, GpuImage& in, GpuImage& out, DescriptorPool& pool, TimeUs t) override;

private:
    Params params_{};
};

} // namespace dcore
