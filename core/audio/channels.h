#pragma once
// Disposición de canales y plegado a estéreo (ITU-R BS.775).
//
// Porte de filmcraft/crates/audio-dsp/src/channels.rs (FilmCraft, © 2026
// ArtCraft Team and the FilmCraft contributors, MIT OR Apache-2.0; ver
// licenses/EFFECTCRAFT_FILMCRAFT.md), a coeficientes fijos y sin reservas
// de memoria (se aplica en el hilo de audio). El 7.1 es una extensión
// propia con el mismo criterio.
//
// Por qué: el mezclador tomaba los canales 0 y 1 de cualquier fuente. En un
// 5.1 (L, R, C, LFE, Ls, Rs) eso tiraba el canal CENTRAL —donde van los
// diálogos de una película— además del LFE y los envolventes: un máster 5.1
// importado sonaba sin voces.
//
// Orden de canales: el de SMPTE/WAVE, que es el que entrega FFmpeg:
//   5.1: L, R, C, LFE, Ls, Rs        7.1: L, R, C, LFE, Lb, Rb, Ls, Rs
// Plegado BS.775 (tabla 2, filas «3/2»), con k = 1/√2 (−3 dB):
//   Lo = L + k·C + k·Ls,  Ro = R + k·C + k·Rs   (LFE fuera, salvo Mixdown)
#include <cmath>
#include <cstddef>

namespace dcore {

// Cómo se pliega el 5.1/7.1 a estéreo (la preferencia «5.1 Mixdown Type» de
// Premiere). FrontRear es BS.775 y el valor por defecto.
enum class Mixdown { Front, FrontRear, FrontLfe, FrontRearLfe };

inline constexpr int kMaxFoldChannels = 8;

// Coeficientes de un canal de origen hacia L y R.
struct StereoFold {
    int channels = 2;
    float l[kMaxFoldChannels] = {};
    float r[kMaxFoldChannels] = {};
};

// El plegado de una fuente de `srcChannels` canales a estéreo.
//   1 → L = R = M (el mono suena en los dos lados, a ganancia unidad)
//   2 → identidad
//   6 → BS.775 · 8 → BS.775 con los traseros y laterales a −3 dB
//   otro número (3, 4, 5, 7, > 8): los dos primeros canales como L y R (no
//   hay un orden estándar que permita hacer otra cosa con seguridad).
inline StereoFold stereoFold(int srcChannels, Mixdown mix = Mixdown::FrontRear) {
    constexpr float k = 0.70710678118654752f;
    const bool rear = mix == Mixdown::FrontRear || mix == Mixdown::FrontRearLfe;
    const bool lfe = mix == Mixdown::FrontLfe || mix == Mixdown::FrontRearLfe;
    StereoFold f;
    f.channels = srcChannels < 1 ? 1 : (srcChannels > kMaxFoldChannels ? kMaxFoldChannels : srcChannels);
    switch (srcChannels) {
        case 1: f.l[0] = 1.f; f.r[0] = 1.f; break;
        case 6:
        case 8:
            f.l[0] = 1.f; f.r[1] = 1.f;                     // L, R
            f.l[2] = k;   f.r[2] = k;                       // C
            if (lfe) { f.l[3] = k; f.r[3] = k; }            // LFE
            if (rear) {
                f.l[4] = k; f.r[5] = k;                     // Ls, Rs (5.1) · Lb, Rb (7.1)
                if (srcChannels == 8) { f.l[6] = k; f.r[7] = k; }   // Ls, Rs (7.1)
            }
            break;
        default:   // 2 y los números sin orden estándar: los dos primeros
            f.l[0] = 1.f;
            f.r[srcChannels >= 2 ? 1 : 0] = 1.f;
            break;
    }
    return f;
}

// Pliega una muestra intercalada de `f.channels` canales.
inline void foldSample(const StereoFold& f, const float* in, float& l, float& r) {
    float a = 0.f, b = 0.f;
    for (int c = 0; c < f.channels; ++c) { a += f.l[c] * in[c]; b += f.r[c] * in[c]; }
    l = a; r = b;
}

} // namespace dcore
