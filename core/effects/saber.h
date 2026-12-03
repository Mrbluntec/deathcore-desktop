// NÚCLEO · Sable de luz (Saber de VideoCopilot): la matemática pura.
//
// POR QUÉ EXISTE:
//   El sable de luz convierte un TRAZO (la tinta de una capa: el trazo de una
//   forma, una línea) en una hoja de luz con filo: el trazo se ensancha
//   (la hoja), se le pone un núcleo blanco y se tiñe con el color del calor.
//
//   Aquí vive toda la aritmética sin GPU: los puntos del trazo, las esquinas
//   redondeadas, las intersecciones, el núcleo de caja submuestreado y las
//   curvas de calor. Compila y se prueba sin Vulkan ni Qt; el nodo Vulkan
//   está en render/effects/saber.*.
//
// EL RE (VideoCopilot/Saber.plugin, Mac):
//   · `Main` 0x1e588 → `light_saber::Apply` → `FUN_00013cac`
//   · `CreatePoints` 0x7f94  → los puntos del trazo
//   · `DrawRoundCorner` 0x97b4 → las esquinas redondeadas
//   · `LineIntersection` 0xa240 → el corte de dos rectas
//   · `SaberIntersectCanvas` 0xa48c → el recorte al lienzo
//   · `ApplySubsampledBoxBlurKernel` 0xaa70 y `BlurReadBox` 0xabd4 → el núcleo
//     de caja (el original lo hace sobre UN solo canal: la cadena del binario
//     lo llama `DoBoxBlurSingleChannel`)
//   · `ReadCorner` 0xacd8 → la esquina redondeada
//   · Structs: `LightSaberParams`, `HeatParams`
//
// DOS MODELOS, UNA SOLA IDEA:
//   · El VECTORIAL (aquí, arriba): el trazo es una polilínea; la hoja es el
//     trazo desplazado (de ahí las esquinas redondeadas y las intersecciones).
//   · El RASTER (lo que dibuja la GPU): la capa llega como una textura; la
//     hoja es la DILATACIÓN de su alfa. `saberDilate` es el equivalente de
//     raster de "desplazar el trazo", y `saberBoxBlur` es el núcleo de caja
//     que el original usa para el resplandor.
//   Las dos caras dan el mismo resultado geométrico: un trazo engordado.
#pragma once

#include <cstdint>
#include <vector>

#include "../graphics/path.h"

namespace dcore {

// Los parámetros del sable (los de `LightSaberParams` en el original).
struct LightSaberParams {
    float glowSize = 0.4f;      // 0..1 el ancho de la hoja
    float glowSpread = 0.5f;    // 0..1 la caída del resplandor
    float mix = 1.f;            // 0..1 cuánto se mezcla con el original
    float mixGlow = 1.f;        // 0..1 cuánto brilla
    float direction = 0.f;      // -1..1 hacia dónde se inclina el filo
    float softness = 0.f;       // 0..1 la suavidad del borde
    float center = 0.5f;        // 0..1 dónde cae la banda del filo
    float feather = 0.f;        // 0..1 el difuminado del filo
    float intensity = 1.f;      // 0..2 la intensidad
};

// El calor: el color con el que se tiñe el filo.
struct HeatParams {
    float amount = 0.f;         // 0..1 cuánto calor
    float direction = 0.f;      // -1..1 hacia dónde
    float center = 0.5f;        // 0..1 dónde
    float spread = 0.5f;        // 0..1 el ancho
};

// Un punto del trazo (en píxeles del lienzo).
struct SaberPoint {
    float x = 0.f;
    float y = 0.f;
};

// Lo que el sable pinta en un punto: la hoja (0..1) y el calor (0..1).
struct SaberSample {
    float blade = 0.f;
    float heat = 0.f;
};

// La polilínea del sable: descompone el camino en sus puntos y redondea las
// esquinas (RE: `CreatePoints` + `DrawRoundCorner` + `ReadCorner`).
// `cornerRadius` es el radio del redondeo en píxeles (0 = esquinas vivas) y
// `cornerSamples` cuántos puntos pone en cada arco.
std::vector<SaberPoint> saberBuildPoints(const Path& path, float cornerRadius,
                                         int cornerSamples);

// La intersección de dos rectas (RE: `LineIntersection`).
// `t` y `u` son los parámetros sobre cada segmento: si ambos caen en 0..1,
// las rectas se cortan como SEGMENTOS (un trazo que se cruza consigo mismo).
// Devuelve false si las rectas son paralelas (o degeneradas).
bool saberLineIntersection(const SaberPoint& a0, const SaberPoint& a1,
                            const SaberPoint& b0, const SaberPoint& b1,
                            SaberPoint* out, float* t = nullptr, float* u = nullptr);

// Recorta la polilínea al lienzo (RE: `SaberIntersectCanvas`): lo que queda
// fuera de la caja (0,0)-(w,h) disappears, y los tramos que la cruzan se
// cortan en sus dos extremos.
std::vector<SaberPoint> saberIntersectCanvas(const std::vector<SaberPoint>& pts,
                                              float w, float h);

// El núcleo de caja submuestreado (RE: `ApplySubsampledBoxBlurKernel` y
// `BlurReadBox`): el promedio de `taps` muestras repartidas por la caja de
// radio `radius`, sobre UN solo canal (el alfa del trazo).
// `taps` impar: la muestra central cae en el centro y el pico se conserva.
// Con `taps` == 2*radius+1 el kernel es la caja exacta; con menos, es la
// versión submuestreada (la barata del original).
std::vector<float> saberBoxBlur(const std::vector<float>& src, uint32_t w, uint32_t h,
                                int radius, int taps);

// La dilatación: el máximo separable. Es el equivalente de raster de
// "desplazar el trazo" (en el mundo vectorial, desplazar la polilínea), y es
// lo que engorda la tinta hasta darle el ancho de la hoja.
std::vector<float> saberDilate(const std::vector<float>& src, uint32_t w, uint32_t h,
                                int radius);

// El radio de la hoja (el medio ancho del sable) en píxeles, según glowSize y
// glowSpread. Es el `radius` que se pasa a `saberDilate`.
float saberBladeRadius(const LightSaberParams& p);

// El radio del resplandor (el halo) en píxeles: la hoja más su caída.
float saberGlowRadius(const LightSaberParams& p);

// La curva de calor: el color con el que se tiñe el filo. `t` de 0 (el cuerpo
// de la hoja) a 1 (el filo al rojo vivo).
void saberHeatColor(float t, float* rgb);

// El perfil de la hoja en un punto:
//   · `coreValue`  0..1 la tinta del trazo (el núcleo blanco del sable),
//   · `beamValue`  0..1 la hoja (el trazo engordado). El llamante puede
//     pasarla YA difuminada (el shader le pasa el valor de su borde
//     suavizado): el difuminado es lo que da a la banda de calor su
//     transición en vez de un escalón.
//   · `bladeSide`  -1..1 el lado del punto respecto de la dirección pedida
//     por `LightSaberParams::direction` (1 = el lado pedido),
//   · `heatSide`   -1..1 lo mismo para la dirección del calor.
SaberSample saberBladeProfile(float coreValue, float beamValue, float bladeSide,
                              float heatSide, const LightSaberParams& p, const HeatParams& h);

} // namespace dcore
