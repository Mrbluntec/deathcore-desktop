#pragma once
// ESCRITORIO · El refinado de una máscara vectorial en la GPU.
//
// El rasterizador de caminos (render/vk/path_renderer.*) deja la COBERTURA
// del camino en el alfa de una imagen (1 dentro, 0 fuera, con MSAA en el
// borde ✓). Este efecto le da lo que antes solo sabía hacer el rasterizador
// de CPU (app/studio/mask_render.cpp ✓):
//
//   · el DIFUMINADO (feather) y el ENGORDE (expansion), con un desenfoque de
//     caja separable (dos pases: X y luego Y ✓);
//   · la INVERSIÓN y la OPACIDAD de la máscara;
//   · la COMBINACIÓN con las máscaras anteriores de la capa (los modos de
//     After Effects: sumar, restar, intersecar, diferencia ✓).
//
// Lo instancia el dibujante (no lo usa la persona) ✓: está en el registro
// como efecto interno ("mask_refine" ✓).
#include "../vk/effect_node.h"
#include "../vk/gpu_image.h"
#include "../vk/descriptor_pool.h"
#include <vulkan/vulkan.h>
#include <algorithm>
#include <cmath>

namespace dcore {

class MaskRefineEffect : public GpuEffectNode {
public:
    // Los parámetros de un pase (ver shaders/mask_refine.frag ✓).
    struct Params {
        float dirX, dirY;      // el paso de un téxel (X o Y)
        float radius;         // el radio de la caja, en píxeles
        float center;         // el nivel del borde nuevo (0.5 = sin engorde)
        float halfW;          // la media anchura de la rampa
        float opacity;        // la opacidad de la máscara (0..1)
        int stage;            // 0 = desenfoque X · 1 = desenfoque Y + el resto
        int invert;           // 1 = invertir
        int mode;             // 0 sumar · 1 restar · 2 intersecar · 3 diferencia
        int first;            // 1 = la primera máscara de la capa (sin acumulador)
    };

    // El radio de la caja y el nivel del borde para un difuminado y un
    // engorde (en píxeles del lienzo). Sobre un borde recto la caja de radio
    // R deja una rampa de cobertura de anchura 2R; el borde nuevo está en
    // c = 0.5 − expansion/2R y la rampa del difuminado mide halfW = f/2R.
    //
    // R tiene que dejar ese borde DENTRO de (0, 1): antes R = f + |e|, y sin
    // difuminado el borde caía en c = 1 (al encoger) o en c = 0 (al engordar),
    // así que la máscara nunca pasaba de 0,5: al encoger, el interior quedaba
    // a media opacidad; al engordar, TODO el exterior quedaba a media opacidad.
    struct Levels { float radius, center, halfW; };
    static Levels levelsFor(float featherPx, float expansionPx) {
        const float f = std::max(featherPx, 0.f);
        const float e = std::fabs(expansionPx);
        const float radius = e > 0.f ? e + std::max(f, 1.f) : f;
        if (radius <= 0.f) return {0.f, 0.5f, 0.5f};
        return {radius, 0.5f - expansionPx / (2.f * radius), std::max(f, 0.5f) / (2.f * radius)};
    }

    explicit MaskRefineEffect(VulkanContext& ctx);

    // Los parámetros los pone el dibujante (cambian entre los dos pases ✓).
    void setParams(const Params& p) { params_ = p; }
    void fillParams(TimeUs, void* out) override { *static_cast<Params*>(out) = params_; }

    // Un pase: `in` → `out`, con `accum` como el acumulador de las máscaras
    // anteriores (nullptr = no hay acumulador ✓).
    void apply(VkCommandBuffer cmd, GpuImage& in, GpuImage& out,
               DescriptorPool& pool, TimeUs t, VkImageView accum);

private:
    Params params_{};
};

} // namespace dcore
