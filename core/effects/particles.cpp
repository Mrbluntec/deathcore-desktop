// NÚCLEO · La simulación de partículas (ver particles.h para el porqué).
//
// Tres piezas, en orden de llamada:
//   1. hash entero (splitmix64) — el "azar" sin RNG con estado;
//   2. la rejilla de nacimientos — la partícula i nace EXACTAMENTE en i/rate;
//   3. la balística cerrada — posición en t sin integrar fotograma a
//      fotograma, más la turbulencia como desplazamiento por octavas.
#include "particles.h"
// M_PI no lo da MinGW (el núcleo tiene que compilar en cualquier plataforma).
#include "../util/pi.h"
#include <cmath>
#include <algorithm>

namespace dcore {
namespace particles {
namespace {

// ── Hash entero (splitmix64): determinista por construcción ────────────────
// Sin libm, sin estado: hash(semilla, índice) es un valor puro.
inline uint64_t mix64(uint64_t x) {
    x += 0x9E3779B97F4A7C15ull;
    x = (x ^ (x >> 30)) * 0xBF58476D1CE4E5B9ull;
    x = (x ^ (x >> 27)) * 0x94D049BB133111EBull;
    return x ^ (x >> 31);
}
inline uint64_t hash2(uint64_t a, uint64_t b) { return mix64(mix64(a) ^ (b * 0xD1B54A32D192ED03ull)); }

// Hash → float en [0,1): los 24 bits altos (todos con el mismo peso).
inline float unit01(uint64_t h) {
    return float(h >> 40) * (1.f / 16777216.f);
}

// ── Rejilla de nacimientos ──────────────────────────────────────────────────
// La partícula i nace en i/rate. Solo es viva si su edad no pasó su vida
// (que varía por hash). El rango de índices candidatos queda acotado por la
// vida MÁXIMA: nunca se recorre toda la historia.
inline float lifeOf(const Params& p, uint64_t i) {
    const float j = unit01(hash2(p.seed, 0x1000 + i)); // 0..1
    const float var = std::max(0.f, p.lifeVar);
    return std::max(0.05f, p.life * (1.f + var * (2.f * j - 1.f)));
}

// ── Balística cerrada con rozamiento exponencial ───────────────────────────
// dv/dt = -k·v + g  →  v(t) = v0·e^(-kt) + (g/k)(1-e^(-kt))
// x(t)  = x0 + (v0/k)(1-e^(-kt)) + (g/k)(t - (1-e^(-kt))/k)
// Con k=0 (sin rozamiento): x = x0 + v0·t + g·t²/2.
inline void ballistic(float x0, float y0, float vx0, float vy0,
                      float gx, float gy, float k, float age,
                      float& x, float& y, float& vx, float& vy) {
    if (k <= 1e-6f) {
        x = x0 + vx0 * age + 0.5f * gx * age * age;
        y = y0 + vy0 * age + 0.5f * gy * age * age;
        vx = vx0 + gx * age;
        vy = vy0 + gy * age;
        return;
    }
    const float e = std::exp(-k * age);
    const float invK = 1.f / k;
    const float oneMinus = 1.f - e;
    x = x0 + vx0 * invK * oneMinus + gx * invK * (age - invK * oneMinus);
    y = y0 + vy0 * invK * oneMinus + gy * invK * (age - invK * oneMinus);
    vx = vx0 * e + gx * invK * oneMinus;
    vy = vy0 * e + gy * invK * oneMinus;
}

// ── Ruido de valor 2D, 2 octavas, por hash ─────────────────────────────────
// Desplazamiento (no fuerza): la turbulencia no integra, se SUMA a la
// posición — por eso scrub y reproducción coinciden exactamente.
inline float lattice(uint64_t seed, int32_t ix, int32_t iy, double t) {
    // t entra cuantizado a 1/240 s: rejilla temporal estable para el hash
    // (el mismo instante → la misma celda → el mismo valor).
    const int64_t ti = int64_t(t * 240.0);
    return unit01(hash2(seed, mix64(uint64_t(int64_t(ix)) * 0x842C2131ull
                                    ^ (uint64_t(int64_t(iy)) << 32)
                                    ^ uint64_t(ti) * 0x632BE59BD9B4E019ull))) * 2.f - 1.f;
}
inline float fade(float u) { return u * u * (3.f - 2.f * u); } // smoothstep

inline float valueNoise(uint64_t seed, float px, float py, double t) {
    const float fx = std::floor(px), fy = std::floor(py);
    const int32_t ix = int32_t(fx), iy = int32_t(fy);
    const float tx = fade(px - fx), ty = fade(py - fy);
    const float v00 = lattice(seed, ix, iy, t),     v10 = lattice(seed, ix + 1, iy, t);
    const float v01 = lattice(seed, ix, iy + 1, t), v11 = lattice(seed, ix + 1, iy + 1, t);
    return (v00 + (v10 - v00) * tx) * (1.f - ty)
         + (v01 + (v11 - v01) * tx) * ty;
}

} // namespace

size_t countAlive(const Params& p, double t) {
    if (t <= 0.0) return 0;
    const float rate = std::max(0.01f, p.rate);
    const float lifeMax = std::max(0.05f, p.life) * (1.f + std::max(0.f, p.lifeVar));
    const double bornHi = std::floor(t * rate);                    // último nacido
    const double bornLo = std::max(0.0, std::ceil((t - lifeMax) * rate - 1e-9)); // primer vivo posible
    if (bornHi < bornLo) return 0;
    // Tope: si el rango supera maxCount, se rastrilla con stride entero —
    // MISMA regla que simulate(), para que ambos devuelvan lo mismo.
    const int64_t range = bornHi - bornLo + 1;
    if (range <= int64_t(p.maxCount)) return size_t(range);
    const int64_t stride = (range + int64_t(p.maxCount) - 1) / int64_t(p.maxCount);
    return size_t((range - 1) / stride + 1);
}

size_t simulate(const Params& p, double t, Particle* out, size_t cap) {
    if (!out || cap == 0 || t <= 0.0) return 0;
    const float rate = std::max(0.01f, p.rate);
    const float lifeMax = std::max(0.05f, p.life) * (1.f + std::max(0.f, p.lifeVar));

    const int64_t bornHi = int64_t(std::floor(t * rate));
    const int64_t bornLo = std::max<int64_t>(0, int64_t(std::ceil((t - lifeMax) * rate - 1e-9)));
    if (bornHi < bornLo) return 0;

    // Rastrillado si el rango supera el tope (misma regla que countAlive).
    int64_t stride = 1;
    const int64_t range = bornHi - bornLo + 1;
    if (range > int64_t(p.maxCount)) stride = (range + int64_t(p.maxCount) - 1) / int64_t(p.maxCount);

    const float ex = p.emitX * p.width, ey = p.emitY * p.height;
    const float gDown = std::max(0.f, p.gravity);
    const float drag = std::max(0.f, p.drag);
    const float sizeVar = std::max(0.f, p.sizeVar);
    const float spreadHalf = std::max(0.f, p.spread) * 0.5f;
    const double ts = t; // el tiempo del ruido (no cuantizado aquí)

    size_t n = 0;
    for (int64_t i = bornLo; i <= bornHi; i += stride) {
        if (n >= cap) break;
        const uint64_t h = hash2(p.seed, uint64_t(i)); // identidad de la partícula
        const double birth = double(i) / double(rate);
        const float age = float(t - birth);
        if (age < 0.f) continue;
        const float life = lifeOf(p, uint64_t(i));
        if (age > life) continue;

        // Dirección dentro del cono + velocidad con variación.
        const float angJit = spreadHalf > 0.f ? (unit01(hash2(h, 0x2000)) * 2.f - 1.f) * spreadHalf : 0.f;
        const float ang = (p.angle + angJit) * float(M_PI) / 180.f;
        const float spdJit = 1.f + std::max(0.f, p.speedVar) * (unit01(hash2(h, 0x2001)) * 2.f - 1.f);
        const float spd = std::max(0.f, p.speed) * spdJit;
        const float vx0 = std::cos(ang) * spd, vy0 = std::sin(ang) * spd;

        // Punto de emisión con dispersión.
        const float jx = (unit01(hash2(h, 0x2002)) * 2.f - 1.f) * p.jitter;
        const float jy = (unit01(hash2(h, 0x2003)) * 2.f - 1.f) * p.jitter;
        const float bx = ex + jx, by = ey + jy;

        float x, y, vx, vy;
        ballistic(bx, by, vx0, vy0, 0.f, gDown, drag, age, x, y, vx, vy);

        // Turbulencia como desplazamiento por octavas (2): se suma DESPUÉS
        // de la balística — nunca entra en la velocidad.
        if (p.turbulence > 0.f) {
            const float fadeAge = 1.f - age / life; // nace llena, muere en calma
            const float s = std::max(0.01f, p.turbulenceScale) * 0.01f; // remolinos de ~100 px
            const float n1 = valueNoise(hash2(h, 0x3000), x * s, y * s, ts);
            const float n2 = valueNoise(hash2(h, 0x3001), x * s * 2.13f + 7.7f, y * s * 2.13f - 3.1f, ts * 1.7f);
            const float amp = p.turbulence * fadeAge;
            x += amp * n1;
            y += amp * n2;
        }

        Particle& q = out[n++];
        q.x = x; q.y = y;
        q.vx = vx; q.vy = vy;   // la velocidad AHORA (no la inicial)
        q.age01 = age / life;
        const float szJit = 1.f + sizeVar * (unit01(hash2(h, 0x2004)) * 2.f - 1.f);
        q.size = std::max(0.5f, p.size) * szJit;
        q.rot = unit01(hash2(h, 0x2005)) * float(M_PI); // giro inicial
        q.spin = (unit01(hash2(h, 0x2006)) * 2.f - 1.f) * 2.f; // rad sobre la vida
        q.seedF = unit01(hash2(h, 0x2007));
        q.birthX = bx; q.birthY = by; q.pad2 = 0.f;
    }
    return n;
}

} // namespace particles
} // namespace dcore
