#include "shader_elements.h"
#include <QObject>
#include <algorithm>
#include <cmath>
#include <cstring>

namespace dcore::studio {

namespace {

constexpr float kPi = 3.14159265358979323846f;

inline uint8_t toU8(float v) {
    return uint8_t(std::clamp(v, 0.f, 1.f) * 255.f + 0.5f);
}

inline void writePremul(uint8_t* p, float r, float g, float b, float a) {
    a = std::clamp(a, 0.f, 1.f);
    p[0] = toU8(r * a);
    p[1] = toU8(g * a);
    p[2] = toU8(b * a);
    p[3] = toU8(a);
}

inline float hash21(float x, float y) {
    float n = std::sin(x * 127.1f + y * 311.7f) * 43758.5453123f;
    return n - std::floor(n);
}

inline float smoothstep(float e0, float e1, float x) {
    float t = std::clamp((x - e0) / (e1 - e0), 0.f, 1.f);
    return t * t * (3.f - 2.f * t);
}

} // namespace

QString shaderElementName(const QString& id) {
    if (id == QLatin1String("aurora"))        return QObject::tr("Aurora Mesh");
    if (id == QLatin1String("plasma"))        return QObject::tr("Plasma / Nebulosa");
    if (id == QLatin1String("cyber_grid"))    return QObject::tr("Retícula Cyber 3D");
    if (id == QLatin1String("liquid_waves"))  return QObject::tr("Ondas Líquidas");
    if (id == QLatin1String("starfield"))     return QObject::tr("Campo de Estrellas");
    if (id == QLatin1String("neon_rings"))    return QObject::tr("Pulso Neón");
    if (id == QLatin1String("light_rays"))    return QObject::tr("Rayos de Luz");
    if (id == QLatin1String("halftone_scan")) return QObject::tr("Halftone / Scanlines");
    if (id == QLatin1String("audio_spectrum")) return QObject::tr("Espectro de Audio (AE)");
    if (id == QLatin1String("audio_waveform")) return QObject::tr("Forma de Onda (AE)");
    return QObject::tr("Shader");
}

bool isShaderClipString(const std::string& bitmapPath, QString* outId) {
    constexpr const char* kPrefix = "shader:";
    if (bitmapPath.rfind(kPrefix, 0) != 0) return false;
    if (outId) *outId = QString::fromStdString(bitmapPath.substr(7));
    return true;
}

bool renderShaderElement(const QString& id, double tSec, uint32_t W, uint32_t H, uint8_t* dst) {
    if (!dst || W == 0 || H == 0) return false;
    const float t = float(tSec);
    const float invW = 1.f / float(W);
    const float invH = 1.f / float(H);
    const float aspect = float(W) * invH;

    if (id == QLatin1String("aurora")) {
        // 4 blobs suaves orbitando (violeta, esmeralda, cian, coral) sobre fondo profundo
        const float cx0 = 0.25f + 0.18f * std::sin(t * 0.7f);
        const float cy0 = 0.30f + 0.16f * std::cos(t * 0.5f);
        const float cx1 = 0.75f + 0.16f * std::cos(t * 0.6f + 1.1f);
        const float cy1 = 0.35f + 0.18f * std::sin(t * 0.8f);
        const float cx2 = 0.50f + 0.22f * std::sin(t * 0.55f + 2.4f);
        const float cy2 = 0.72f + 0.14f * std::cos(t * 0.65f + 0.7f);
        const float cx3 = 0.20f + 0.20f * std::cos(t * 0.45f + 4.0f);
        const float cy3 = 0.75f + 0.15f * std::sin(t * 0.50f + 1.8f);
        for (uint32_t y = 0; y < H; ++y) {
            const float v = (float(y) + 0.5f) * invH;
            uint8_t* row = dst + size_t(y) * W * 4;
            for (uint32_t x = 0; x < W; ++x) {
                const float u = (float(x) + 0.5f) * invW;
                const float d0 = std::exp(-((u - cx0) * (u - cx0) + (v - cy0) * (v - cy0)) * 5.0f);
                const float d1 = std::exp(-((u - cx1) * (u - cx1) + (v - cy1) * (v - cy1)) * 5.0f);
                const float d2 = std::exp(-((u - cx2) * (u - cx2) + (v - cy2) * (v - cy2)) * 4.5f);
                const float d3 = std::exp(-((u - cx3) * (u - cx3) + (v - cy3) * (v - cy3)) * 5.5f);
                const float r = 0.04f + 0.52f * d0 + 0.08f * d1 + 0.12f * d2 + 0.88f * d3;
                const float g = 0.05f + 0.26f * d0 + 0.82f * d1 + 0.58f * d2 + 0.28f * d3;
                const float b = 0.10f + 0.94f * d0 + 0.62f * d1 + 0.96f * d2 + 0.45f * d3;
                writePremul(row + x * 4, r, g, b, 1.f);
            }
        }
        return true;
    }

    if (id == QLatin1String("plasma")) {
        for (uint32_t y = 0; y < H; ++y) {
            const float v = (float(y) * invH - 0.5f) * 4.0f;
            uint8_t* row = dst + size_t(y) * W * 4;
            for (uint32_t x = 0; x < W; ++x) {
                const float u = (float(x) * invW - 0.5f) * 4.0f * aspect;
                float val = std::sin(u * 1.4f + t * 1.3f);
                val += std::sin(v * 1.6f - t * 1.1f);
                val += std::sin((u + v) * 1.2f + t * 0.9f);
                val += std::sin(std::hypot(u, v) * 2.2f - t * 1.7f);
                val *= 0.25f;
                const float r = 0.50f + 0.50f * std::sin(val * kPi + 0.2f);
                const float g = 0.45f + 0.45f * std::sin(val * kPi + 2.1f);
                const float b = 0.55f + 0.45f * std::sin(val * kPi + 4.2f);
                writePremul(row + x * 4, r, g, b, 1.f);
            }
        }
        return true;
    }

    if (id == QLatin1String("cyber_grid")) {
        const float horizon = 0.44f;
        for (uint32_t y = 0; y < H; ++y) {
            const float v = (float(y) + 0.5f) * invH;
            uint8_t* row = dst + size_t(y) * W * 4;
            if (v < horizon) {
                // Cielo synthwave + brillo en el horizonte
                const float h = v / horizon;
                const float glow = std::pow(h, 4.0f);
                for (uint32_t x = 0; x < W; ++x) {
                    const float r = 0.03f + 0.35f * glow;
                    const float g = 0.02f + 0.12f * glow;
                    const float b = 0.10f + 0.48f * glow;
                    writePremul(row + x * 4, r, g, b, 1.f);
                }
            } else {
                const float dy = std::max(0.008f, v - horizon);
                const float z = 0.32f / dy;
                const float gz = z + t * 2.4f;
                const float fz = std::abs(gz - std::round(gz));
                const float lineZ = 1.f - smoothstep(0.015f, 0.06f, fz);
                const float fog = smoothstep(0.0f, 0.22f, dy);
                for (uint32_t x = 0; x < W; ++x) {
                    const float u = ((float(x) + 0.5f) * invW - 0.5f) * 2.0f * aspect;
                    const float gx = u * z * 0.75f;
                    const float fx = std::abs(gx - std::round(gx));
                    const float lineX = 1.f - smoothstep(0.015f, 0.06f, fx);
                    const float grid = std::max(lineX, lineZ) * fog;
                    const float hGlow = std::exp(-dy * 16.f);
                    const float r = 0.03f + 0.58f * grid + 0.45f * hGlow;
                    const float g = 0.02f + 0.90f * grid * 0.85f + 0.15f * hGlow;
                    const float b = 0.08f + 0.98f * grid + 0.65f * hGlow;
                    writePremul(row + x * 4, r, g, b, 1.f);
                }
            }
        }
        return true;
    }

    if (id == QLatin1String("liquid_waves")) {
        for (uint32_t y = 0; y < H; ++y) {
            const float v = (float(y) + 0.5f) * invH;
            uint8_t* row = dst + size_t(y) * W * 4;
            for (uint32_t x = 0; x < W; ++x) {
                const float u = (float(x) + 0.5f) * invW;
                float p = u * 6.0f * aspect;
                float q = v * 6.0f;
                for (int k = 1; k <= 3; ++k) {
                    const float fk = float(k);
                    p += 0.45f / fk * std::sin(fk * q + t * (1.1f + 0.3f * fk));
                    q += 0.45f / fk * std::cos(fk * p - t * (0.9f + 0.2f * fk));
                }
                const float w = 0.5f + 0.5f * std::sin(p + q);
                const float spec = std::pow(w, 4.0f);
                const float r = 0.04f + 0.22f * w + 0.65f * spec;
                const float g = 0.14f + 0.62f * w + 0.35f * spec;
                const float b = 0.24f + 0.70f * w + 0.25f * spec;
                writePremul(row + x * 4, r, g, b, 1.f);
            }
        }
        return true;
    }

    if (id == QLatin1String("starfield")) {
        // Estrellas con canal alfa (se pueden superponer con Screen/Add o sobre fondo oscuro)
        std::memset(dst, 0, size_t(W) * H * 4);
        const int numStars = 260;
        for (int i = 0; i < numStars; ++i) {
            const float fi = float(i) + 1.f;
            const float sx = hash21(fi, 1.37f);
            const float sy = hash21(fi, 7.91f);
            const float depth = 0.25f + 0.75f * hash21(fi, 3.13f);
            const float speed = 0.06f * depth;
            const float u = std::fmod(sx + t * speed + 10.f, 1.f);
            const float v = sy;
            const int px = int(u * float(W));
            const int py = int(v * float(H));
            const float twinkle = 0.55f + 0.45f * std::sin(t * (2.5f + depth * 5.0f) + fi * 1.7f);
            const float rad = 1.0f + depth * 2.2f;
            const int ir = int(std::ceil(rad));
            const float tint = hash21(fi, 11.3f);
            const float cr = tint > 0.7f ? 0.78f : 1.0f;
            const float cg = 0.90f;
            const float cb = tint < 0.3f ? 0.80f : 1.0f;
            for (int dy = -ir; dy <= ir; ++dy) {
                const int yy = py + dy;
                if (yy < 0 || yy >= int(H)) continue;
                uint8_t* row = dst + size_t(yy) * W * 4;
                for (int dx = -ir; dx <= ir; ++dx) {
                    const int xx = px + dx;
                    if (xx < 0 || xx >= int(W)) continue;
                    const float dist = std::hypot(float(dx), float(dy)) / rad;
                    if (dist >= 1.f) continue;
                    const float a = std::pow(1.f - dist, 2.2f) * twinkle;
                    uint8_t* p = row + xx * 4;
                    p[0] = uint8_t(std::min(255, int(p[0]) + int(cr * a * 255.f)));
                    p[1] = uint8_t(std::min(255, int(p[1]) + int(cg * a * 255.f)));
                    p[2] = uint8_t(std::min(255, int(p[2]) + int(cb * a * 255.f)));
                    p[3] = uint8_t(std::min(255, int(p[3]) + int(a * 255.f)));
                }
            }
        }
        return true;
    }

    if (id == QLatin1String("neon_rings")) {
        // Anillos concéntricos luminosos con canal alfa
        for (uint32_t y = 0; y < H; ++y) {
            const float ny = ((float(y) + 0.5f) * invH - 0.5f) * 2.0f;
            uint8_t* row = dst + size_t(y) * W * 4;
            for (uint32_t x = 0; x < W; ++x) {
                const float nx = ((float(x) + 0.5f) * invW - 0.5f) * 2.0f * aspect;
                const float dist = std::hypot(nx, ny);
                const float wave = std::fmod(dist * 4.5f - t * 1.4f + 100.f, 1.f);
                const float ring = std::exp(-std::pow((wave - 0.5f) * 9.5f, 2.0f));
                const float fade = smoothstep(1.35f, 0.1f, dist);
                const float a = std::clamp(ring * fade, 0.f, 1.f);
                const float mix = 0.5f + 0.5f * std::sin(dist * 3.0f - t * 1.8f);
                const float r = 0.55f * (1.f - mix) + 0.04f * mix;
                const float g = 0.36f * (1.f - mix) + 0.88f * mix;
                const float b = 0.96f * (1.f - mix) + 0.72f * mix;
                writePremul(row + x * 4, r, g, b, a);
            }
        }
        return true;
    }

    if (id == QLatin1String("light_rays")) {
        // Rayos radiales volumétricos con canal alfa (ideal en modo Añadir / Pantalla)
        for (uint32_t y = 0; y < H; ++y) {
            const float ny = ((float(y) + 0.5f) * invH - 0.5f) * 2.0f;
            uint8_t* row = dst + size_t(y) * W * 4;
            for (uint32_t x = 0; x < W; ++x) {
                const float nx = ((float(x) + 0.5f) * invW - 0.5f) * 2.0f * aspect;
                const float dist = std::hypot(nx, ny);
                const float ang = std::atan2(ny, nx);
                const float rays = 0.5f + 0.5f * std::sin(ang * 10.f + t * 0.9f)
                                 * std::cos(ang * 6.f - t * 0.55f);
                const float core = std::exp(-dist * 1.9f);
                const float beam = std::pow(std::clamp(rays, 0.f, 1.f), 2.5f) * std::exp(-dist * 0.85f);
                const float a = std::clamp(core * 0.85f + beam * 0.75f, 0.f, 1.f);
                writePremul(row + x * 4, 1.0f, 0.88f, 0.68f, a);
            }
        }
        return true;
    }

    if (id == QLatin1String("halftone_scan")) {
        const float cell = std::max(8.f, float(std::min(W, H)) / 42.f);
        for (uint32_t y = 0; y < H; ++y) {
            const float fy = float(y) / cell;
            const float cy = fy - std::floor(fy) - 0.5f;
            const float scan = (y % 4 == 0) ? 0.78f : 1.0f;
            uint8_t* row = dst + size_t(y) * W * 4;
            for (uint32_t x = 0; x < W; ++x) {
                const float fx = float(x) / cell;
                const float cx = fx - std::floor(fx) - 0.5f;
                const float wave = 0.5f + 0.5f * std::sin(std::floor(fx) * 0.35f + std::floor(fy) * 0.25f - t * 2.8f);
                const float rad = 0.14f + 0.32f * wave;
                const float d = std::hypot(cx, cy);
                const float dot = 1.f - smoothstep(rad - 0.06f, rad + 0.06f, d);
                const float r = (0.04f + 0.50f * dot) * scan;
                const float g = (0.05f + 0.82f * dot * wave) * scan;
                const float b = (0.10f + 0.90f * dot) * scan;
                writePremul(row + x * 4, r, g, b, 1.f);
            }
        }
        return true;
    }

    if (id == QLatin1String("audio_spectrum")) {
        // Barras de espectro simétricas con brillo neón y canal alfa transparente
        std::memset(dst, 0, size_t(W) * H * 4);
        const int bands = 48;
        const float marginX = 0.08f;
        const float spanX = 1.f - 2.f * marginX;
        const float barW = spanX / float(bands);
        for (uint32_t y = 0; y < H; ++y) {
            const float v = (float(y) + 0.5f) * invH;
            const float dy = std::fabs(v - 0.5f);
            uint8_t* row = dst + size_t(y) * W * 4;
            for (uint32_t x = 0; x < W; ++x) {
                const float u = (float(x) + 0.5f) * invW;
                if (u < marginX || u > 1.f - marginX) continue;
                const float local = (u - marginX) / barW;
                const int b = std::clamp(int(local), 0, bands - 1);
                const float frac = local - float(b);
                if (frac < 0.16f || frac > 0.84f) continue;
                const float nb = float(b) / float(bands - 1);
                const float env = 0.55f + 0.45f * std::sin(nb * kPi);
                const float h = (0.04f + 0.28f * env * (0.5f + 0.5f * std::sin(t * 7.2f + float(b) * 0.55f)
                                * std::cos(t * 3.1f - float(b) * 0.27f)));
                const float barMask = 1.f - smoothstep(h - 0.008f, h + 0.008f, dy);
                const float glow = std::exp(-std::max(0.f, dy - h) * 32.f) * 0.35f;
                const float a = std::clamp(barMask + glow, 0.f, 1.f);
                if (a <= 1e-3f) continue;
                const float r = 0.54f * (1.f - nb) + 0.02f * nb;
                const float g = 0.36f * (1.f - nb) + 0.84f * nb;
                const float bl = 0.96f * (1.f - nb) + 0.63f * nb;
                writePremul(row + x * 4, r, g, bl, a);
            }
        }
        return true;
    }

    if (id == QLatin1String("audio_waveform")) {
        // Osciloscopio de onda continua luminosa con canal alfa transparente
        std::memset(dst, 0, size_t(W) * H * 4);
        for (uint32_t x = 0; x < W; ++x) {
            const float u = (float(x) + 0.5f) * invW;
            const float env = std::sin(u * kPi);
            const float wave = (std::sin(u * 26.f - t * 9.5f) * 0.52f
                              + std::sin(u * 54.f + t * 14.0f) * 0.28f
                              + std::cos(u * 13.f - t * 5.2f) * 0.20f) * 0.22f * env;
            const float cy = 0.5f + wave;
            const int yMin = std::max(0, int((cy - 0.05f) * float(H)));
            const int yMax = std::min(int(H) - 1, int((cy + 0.05f) * float(H)));
            const float r = 0.04f + 0.55f * u;
            const float g = 0.88f - 0.45f * u;
            const float b = 0.68f + 0.30f * u;
            for (int y = yMin; y <= yMax; ++y) {
                const float v = (float(y) + 0.5f) * invH;
                const float dist = std::fabs(v - cy);
                const float core = 1.f - smoothstep(0.002f, 0.007f, dist);
                const float glow = std::exp(-dist * 58.f) * 0.65f;
                const float a = std::clamp(core + glow, 0.f, 1.f);
                if (a <= 1e-3f) continue;
                writePremul(dst + (size_t(y) * W + x) * 4,
                            std::min(1.f, r + core * 0.4f),
                            std::min(1.f, g + core * 0.3f),
                            std::min(1.f, b + core * 0.3f), a);
            }
        }
        return true;
    }

    return false;
}

} // namespace dcore::studio
