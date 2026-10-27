#pragma once
// Cadencia como número racional (num/den fotogramas por segundo).
//
// El proyecto y la interfaz guardan la cadencia como double (23.976, 29.97,
// 59.94…), pero esos valores son la forma corta de 24000/1001, 30000/1001 y
// 60000/1001. Antes el exportador hacía av_d2q(29.97) = 2997/100: el archivo
// salía con una cadencia que no es la NTSC estándar (los NLE y las
// plataformas de emisión lo marcan) y el instante de cada fotograma derivaba
// respecto al material de cámara (≈ 3,6 ms por hora).
//
// frameRateFromFps() reconoce las cadencias NTSC y devuelve el racional
// exacto; el resto, exacto si es entero y con denominador 1000 si no.
// frameTimeUs() es aritmética entera: sin deriva por mucho que dure.
#include "time.h"
#include <cmath>
#include <cstdint>
#include <limits>
#include <numeric>

namespace dcore {

struct FrameRate {
    int32_t num = 30;
    int32_t den = 1;
    double fps() const { return den > 0 ? double(num) / double(den) : 0.0; }
    bool valid() const { return num > 0 && den > 0; }
    friend bool operator==(const FrameRate&, const FrameRate&) = default;
};

inline FrameRate frameRateFromFps(double fps) {
    if (!std::isfinite(fps) || fps <= 0) return {0, 1};   // inválida (valid() == false)
    // NTSC: N·1000/1001 con N entero (24, 30, 48, 60, 120, 240…). 29.97 y
    // 29.97002997 (lo que da av_q2d(30000/1001)) llegan aquí los dos.
    const double base = fps * 1001.0 / 1000.0;
    const double rounded = std::round(base);
    if (rounded >= 1 && std::fabs(fps - std::round(fps)) > 1e-3 &&
        std::fabs(base - rounded) < 5e-3)
        return {int32_t(rounded) * 1000, 1001};
    if (std::fabs(fps - std::round(fps)) < 1e-6) return {int32_t(std::round(fps)), 1};
    const int32_t num = int32_t(std::llround(fps * 1000.0));
    const int32_t g = std::gcd(num, 1000);
    return {num / g, 1000 / g};
}

// Instante (µs) del fotograma `frame`: frame · den · 10⁶ / num, redondeado.
// Cociente y resto por separado: exacto y sin desbordar int64 (ni __int128,
// que MSVC no tiene).
inline TimeUs frameTimeUs(int64_t frame, FrameRate r) {
    if (frame <= 0 || !r.valid()) return 0;
    const int64_t q = frame / r.num, rem = frame % r.num;
    const int64_t perCycle = int64_t(r.den) * kSecondUs;          // µs de num fotogramas
    if (q > (std::numeric_limits<TimeUs>::max() - perCycle) / perCycle) return std::numeric_limits<TimeUs>::max();
    return q * perCycle + (rem * perCycle + r.num / 2) / r.num;
}

// Número de fotogramas que caben en `duration` (el último empieza antes del
// final, que es exclusivo): techo(duration · num / (den · 10⁶)).
inline int64_t frameCountForDuration(TimeUs duration, FrameRate r) {
    if (duration <= 0 || !r.valid()) return 0;
    const int64_t perCycle = int64_t(r.den) * kSecondUs;
    const int64_t q = duration / perCycle, rem = duration % perCycle;
    int64_t frames = q * r.num + (rem * r.num + perCycle - 1) / perCycle;
    if (frames < 1) frames = 1;
    if (frames > 1 && frameTimeUs(frames - 1, r) >= duration) --frames;
    return frames;
}

} // namespace dcore
