// RENDER · Sable de luz: el nodo de Vulkan.
//
// La mitad GPU del efecto: el trazo (la tinta de la capa) se engorda en dos
// pasadas de dilatación y se compone con el núcleo, el calor y el resplandor.
// La aritmética pura vive en core/effects/saber.h, que es su referencia.
#pragma once

#include <string>
#include <vector>

#include "../../core/effects/saber.h"
#include "../vk/effect_node.h"
#include "../vk/gpu_image.h"

namespace dcore {

class SaberEffect : public GpuEffectNode {
public:
    Property<float> glowSize{0.4f};    // el ancho de la hoja
    Property<float> glowSpread{0.5f};  // la caída del resplandor
    Property<float> mix{1.f};          // cuánto se mezcla con el original
    Property<float> mixGlow{1.f};      // cuánto brilla
    Property<float> direction{0.f};    // la dirección del filo (-1..1)
    Property<float> softness{0.f};     // la suavidad del borde
    Property<float> center{0.5f};      // el núcleo dentro de la hoja
    Property<float> feather{0.f};      // el difuminado del resplandor
    Property<float> intensity{1.f};    // la intensidad

    Property<float> heatAmount{0.f};   // el calor
    Property<float> heatDirection{0.f};
    Property<float> heatCenter{0.5f};
    Property<float> heatSpread{0.5f};

    explicit SaberEffect(VulkanContext& ctx);
    ~SaberEffect() override;

    void fillParams(TimeUs t, void* out) override;
    void apply(VkCommandBuffer cmd, GpuImage& in, GpuImage& out,
               DescriptorPool& pool, TimeUs t) override;

private:
    // Los push constants del shader. OJO: el orden y los tamaños son EXACTAMENTE
    // los del bloque GLSL de shaders/saber.frag (offsets 0, 8, 12, …).
    //
    // Aquí no viajan `center`, `feather` ni el radio de la hoja: el nodo los
    // usa para calcular `horizRadius`, `vertRadius` y `glowRadius`, que son lo
    // que el shader lee de verdad. (Nada de campos muertos en el bloque.)
    struct Push {
        float texel[2];
        float horizRadius;   // la dilatación horizontal
        float vertRadius;    // la vertical (la hoja)
        float glowRadius;    // el radio del resplandor
        float mixAmount;
        float mixGlow;
        float intensity;
        float softness;
        float direction;
        float heatAmount;
        float heatDirection;
        float heatCenter;
        float heatSpread;
        int stage;
    };

    bool ensureScratch(uint32_t w, uint32_t h, VkFormat fmt);
    bool runPass(VkCommandBuffer cmd, GpuImage& t0, GpuImage& t1, GpuImage& t2,
                 GpuImage& dst, DescriptorPool& pool, const Push& push);

    GpuImage scratchH_{};    // la dilatación horizontal
    GpuImage scratchBeam_{}; // la hoja
};

} // namespace dcore
