#pragma once
// NÚCLEO · Resplandor profundo físico (Deep Glow 2): matemática y pirámide de
// niveles sin GPU.
//
// POR QUÉ EXISTE:
//   Un glow clásico con un único desenfoque gaussiano tiene radio fijo y apaga
//   el núcleo brillante demasiado rápido o deja halos planos. Deep Glow 2 suma
//   una pirámide de mipmaps (Kawase / Jimenez downsample + tent upsample) con
//   atenuación física inversamente proporcional a la potencia de la distancia
//   (falloff), umbral cuadrático suave (threshold + thresholdSmooth), relación
//   anamórfica (aspectRatio) y dispersión cromática opcional.
//
//   Aquí vive toda la aritmética pura: planificación de dimensiones por nivel,
//   pesos de atenuación óptica, cálculo de umbral suave y preajustes. Compila
//   y se prueba sin Vulkan ni Qt; el nodo Vulkan está en render/effects/deepglow2.*.

#include <array>
#include <cstdint>

namespace dcore {

struct DeepGlow2Params {
    float radius = 64.f;          // 0..300 px de alcance efectivo
    float exposure = 1.25f;       // 0..5 intensidad multiplicadora del resplandor
    float threshold = 0.45f;      // 0..1 luminancia mínima
    float thresholdSmooth = 0.25f;// 0..1 suavidad del codo cuadrático del umbral
    float falloff = 1.6f;         // 0.2..4.0 exponente de caída física por octava
    float aspectRatio = 0.f;      // -1..1 (-1 vertical, 0 circular, +1 horizontal anamórfico)
    float chromaticAb = 0.f;      // 0..1 aberración cromática radial del halo
    float tintR = 1.f;            // 0..2 tinte rojo
    float tintG = 1.f;            // 0..2 tinte verde
    float tintB = 1.f;            // 0..2 tinte azul
    float unmult = 0.f;           // 0..1 (0 = sobre la imagen, 1 = solo resplandor)
};

struct DeepGlow2Level {
    uint32_t width = 1;
    uint32_t height = 1;
    float weight = 0.f;
    float filterRadiusX = 1.f;
    float filterRadiusY = 1.f;
};

struct DeepGlow2Plan {
    // 6 niveles × (down + up) + prefilter + composite = 13 conjuntos de
    // descriptores por fotograma (holgado dentro del tope de 64 del DescriptorPool).
    static constexpr int kMaxLevels = 6;
    int numLevels = 0;
    std::array<DeepGlow2Level, kMaxLevels> levels{};
    float totalWeight = 1.f;
};

// Ganancia del umbral cuadrático suave sobre luminancia `luma` >= 0.
// Continuo en `threshold - knee` (0) y `threshold + knee`, nunca negativo ni > 1.
float deepGlow2SoftThreshold(float luma, float threshold, float smooth);

// Planifica la pirámide de mipmaps, los pesos normalizados según la ley de
// caída física (`falloff`) y el radio anamórfico del filtro en cada nivel.
DeepGlow2Plan planDeepGlow2(uint32_t srcW, uint32_t srcH, const DeepGlow2Params& p);

// Preajustes listos para usar:
//   0 = Estudio equilibrado · 1 = Neón intenso · 2 = Destello anamórfico · 3 = Sueño difuso
DeepGlow2Params deepGlow2Preset(int index);

} // namespace dcore
