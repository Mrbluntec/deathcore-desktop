// NÚCLEO · Sable de luz (implementación).
//
// OJO: este fichero es la REFERENCIA de la aritmética del efecto. El shader
// (shaders/saber.frag) es su traducción literal: si se toca una fórmula, se
// toca aquí y en el shader, y en ningún otro sitio.
#include "saber.h"

#include <algorithm>
#include <cmath>

namespace dcore {
namespace {

constexpr float kPi = 3.14159265358979323846f;

float clamp01(float v) { return std::clamp(v, 0.f, 1.f); }

// El perfil suave de una rampa (smoothstep) sin resortes.
float smooth01(float x) {
    const float t = clamp01(x);
    return t * t * (3.f - 2.f * t);
}

} // namespace

// ── Los puntos del trazo (RE: `CreatePoints` + `DrawRoundCorner`) ───────────

std::vector<SaberPoint> saberBuildPoints(const Path& path, float cornerRadius,
                                         int cornerSamples) {
    const std::vector<PathPoint> poly = tessellate(path, 0.5f);
    std::vector<SaberPoint> pts;
    pts.reserve(poly.size());
    for (const PathPoint& p : poly) pts.push_back({p.x, p.y});
    if (cornerRadius <= 0.f || pts.size() < 3) return pts;

    const int samples = std::max(2, cornerSamples);
    std::vector<SaberPoint> out;
    out.reserve(pts.size() + size_t(samples) * 4);
    out.push_back(pts.front());

    for (size_t i = 1; i + 1 < pts.size(); ++i) {
        const SaberPoint& prev = pts[i - 1];
        const SaberPoint& cur = pts[i];
        const SaberPoint& next = pts[i + 1];
        const float inLen = std::hypot(cur.x - prev.x, cur.y - prev.y);
        const float outLen = std::hypot(next.x - cur.x, next.y - cur.y);
        if (inLen < 1e-4f || outLen < 1e-4f) { out.push_back(cur); continue; }

        const float ux = (cur.x - prev.x) / inLen, uy = (cur.y - prev.y) / inLen;
        const float vx = (next.x - cur.x) / outLen, vy = (next.y - cur.y) / outLen;
        const float cross = ux * vy - uy * vx;
        const float dot = ux * vx + uy * vy;
        const float turn = std::atan2(cross, dot);
        if (std::fabs(turn) < 1e-3f) { out.push_back(cur); continue; }

        // El arco que sustituye a la esquina: tangente a los dos tramos.
        // El ángulo interior es π - |giro|, así que la distancia de tangencia
        // es R·tan(|giro|/2) y el centro está a R/cos(|giro|/2) sobre la
        // bisector INTERIOR (la que va de -u a v).
        const float half = 0.5f * std::fabs(turn);
        float tanLen = cornerRadius * std::tan(half);
        tanLen = std::min(tanLen, 0.45f * std::min(inLen, outLen));

        float bx = -ux + vx, by = -uy + vy;
        const float bl = std::hypot(bx, by);
        if (bl < 1e-6f) { out.push_back(cur); continue; }
        bx /= bl; by /= bl;

        const float dCenter = cornerRadius / std::cos(half);
        const float cx = cur.x + bx * dCenter;
        const float cy = cur.y + by * dCenter;
        const float ax = cur.x - ux * tanLen, ay = cur.y - uy * tanLen;
        const float ex = cur.x + vx * tanLen, ey = cur.y + vy * tanLen;
        const float a0 = std::atan2(ay - cy, ax - cx);
        const float a1 = std::atan2(ey - cy, ex - cx);

        float sweep = a1 - a0;
        while (sweep > kPi) sweep -= 2.f * kPi;
        while (sweep < -kPi) sweep += 2.f * kPi;
        if (std::fabs(sweep) < 1e-4f) { out.push_back(cur); continue; }
        // El sentido del barrido es el del giro (no el del atan2).
        if ((cross > 0.f) != (sweep > 0.f)) sweep = -sweep;

        for (int k = 0; k <= samples; ++k) {
            const float a = a0 + sweep * (float(k) / float(samples));
            out.push_back({cx + std::cos(a) * cornerRadius, cy + std::sin(a) * cornerRadius});
        }
    }
    out.push_back(pts.back());
    return out;
}

// ── El corte de dos rectas (RE: `LineIntersection`) ─────────────────────────

bool saberLineIntersection(const SaberPoint& a0, const SaberPoint& a1,
                            const SaberPoint& b0, const SaberPoint& b1,
                            SaberPoint* out, float* t, float* u) {
    const float rx = a1.x - a0.x, ry = a1.y - a0.y;
    const float sx = b1.x - b0.x, sy = b1.y - b0.y;
    const float den = rx * sy - ry * sx;
    if (std::fabs(den) < 1e-9f) return false;  // paralelas (o degeneradas)
    const float qx = b0.x - a0.x, qy = b0.y - a0.y;
    const float tt = (qx * sy - qy * sx) / den;
    const float uu = (qx * ry - qy * rx) / den;
    if (out) { out->x = a0.x + tt * rx; out->y = a0.y + tt * ry; }
    if (t) *t = tt;
    if (u) *u = uu;
    return true;
}

// ── El recorte al lienzo (RE: `SaberIntersectCanvas`) ───────────────────────

std::vector<SaberPoint> saberIntersectCanvas(const std::vector<SaberPoint>& pts,
                                              float w, float h) {
    std::vector<SaberPoint> out;
    if (pts.empty()) return out;
    const float x0 = 0.f, y0 = 0.f, x1 = std::max(0.f, w), y1 = std::max(0.f, h);
    auto push = [&out](const SaberPoint& p) {
        if (out.empty() || std::hypot(out.back().x - p.x, out.back().y - p.y) > 1e-4f)
            out.push_back(p);
    };
    for (size_t i = 0; i + 1 < pts.size(); ++i) {
        const SaberPoint& a = pts[i];
        const SaberPoint& b = pts[i + 1];
        const float dx = b.x - a.x, dy = b.y - a.y;
        // Liang-Barsky: los cuatro semiplanos del lienzo.
        float tMin = 0.f, tMax = 1.f;
        const float p[4] = {-dx, dx, -dy, dy};
        const float q[4] = {a.x - x0, x1 - a.x, a.y - y0, y1 - a.y};
        bool inside = true;
        for (int k = 0; k < 4 && inside; ++k) {
            if (std::fabs(p[k]) < 1e-9f) {
                if (q[k] < 0.f) inside = false;  // paralelo y fuera
            } else {
                const float r = q[k] / p[k];
                if (p[k] < 0.f) { if (r > tMax) inside = false; else tMin = std::max(tMin, r); }
                else { if (r < tMin) inside = false; else tMax = std::min(tMax, r); }
            }
        }
        if (!inside || tMax < tMin) continue;
        push({a.x + dx * tMin, a.y + dy * tMin});
        push({a.x + dx * tMax, a.y + dy * tMax});
    }
    return out;
}

// ── El núcleo de caja (RE: `ApplySubsampledBoxBlurKernel` / `BlurReadBox`) ──

std::vector<float> saberBoxBlur(const std::vector<float>& src, uint32_t w, uint32_t h,
                                int radius, int taps) {
    std::vector<float> out(src.size(), 0.f);
    if (w == 0 || h == 0 || src.size() != size_t(w) * size_t(h)) return out;
    const int r = std::max(0, radius);
    const int t = std::max(1, taps);
    // Las muestras se reparten por la caja: -r, -r + 2r/(t-1), ..., +r.
    // Con t impar, la muestra central cae en el centro (el pico se conserva).
    std::vector<int> offs(static_cast<size_t>(t), 0);
    for (int i = 0; i < t; ++i) {
        const double pos = (t == 1) ? 0.0 : (-double(r) + 2.0 * double(r) * double(i) / double(t - 1));
        offs[size_t(i)] = int(std::lround(pos));
    }
    // Horizontal.
    std::vector<float> tmp(out.size(), 0.f);
    for (uint32_t y = 0; y < h; ++y) {
        const size_t row = size_t(y) * w;
        for (uint32_t x = 0; x < w; ++x) {
            float acc = 0.f;
            for (int i = 0; i < t; ++i) {
                const int64_t sx = std::clamp<int64_t>(int64_t(x) + offs[size_t(i)], 0, int64_t(w) - 1);
                acc += src[row + size_t(sx)];
            }
            tmp[row + x] = acc / float(t);
        }
    }
    // Vertical.
    for (uint32_t y = 0; y < h; ++y) {
        for (uint32_t x = 0; x < w; ++x) {
            float acc = 0.f;
            for (int i = 0; i < t; ++i) {
                const int64_t sy = std::clamp<int64_t>(int64_t(y) + offs[size_t(i)], 0, int64_t(h) - 1);
                acc += tmp[size_t(sy) * w + x];
            }
            out[size_t(y) * w + x] = acc / float(t);
        }
    }
    return out;
}

// ── La dilatación (el trazo engordado) ─────────────────────────────────────

std::vector<float> saberDilate(const std::vector<float>& src, uint32_t w, uint32_t h,
                                int radius) {
    std::vector<float> out(src.size(), 0.f);
    if (w == 0 || h == 0 || src.size() != size_t(w) * size_t(h)) return out;
    const int r = std::max(0, radius);
    if (r == 0) { out = src; return out; }
    // Horizontal: el máximo de la ventana.
    std::vector<float> tmp(out.size(), 0.f);
    for (uint32_t y = 0; y < h; ++y) {
        const size_t row = size_t(y) * w;
        for (uint32_t x = 0; x < w; ++x) {
            float best = 0.f;
            for (int dx = -r; dx <= r; ++dx) {
                const int64_t sx = std::clamp<int64_t>(int64_t(x) + dx, 0, int64_t(w) - 1);
                best = std::max(best, src[row + size_t(sx)]);
            }
            tmp[row + x] = best;
        }
    }
    // Vertical.
    for (uint32_t y = 0; y < h; ++y) {
        for (uint32_t x = 0; x < w; ++x) {
            float best = 0.f;
            for (int dy = -r; dy <= r; ++dy) {
                const int64_t sy = std::clamp<int64_t>(int64_t(y) + dy, 0, int64_t(h) - 1);
                best = std::max(best, tmp[size_t(sy) * w + x]);
            }
            out[size_t(y) * w + x] = best;
        }
    }
    return out;
}

// ── Los radios ──────────────────────────────────────────────────────────────

float saberBladeRadius(const LightSaberParams& p) {
    const float size = clamp01(p.glowSize);
    const float spread = clamp01(p.glowSpread);
    const float r = 2.f + 30.f * size * (0.35f + 0.65f * spread);
    return std::clamp(r, 2.f, 32.f);
}

float saberGlowRadius(const LightSaberParams& p) {
    const float spread = clamp01(p.glowSpread);
    // El "feather" ensancha el halo: el resplandor llega más lejos y se
    // apaga más despacio.
    return saberBladeRadius(p) * (0.6f + 1.4f * spread) * (1.f + clamp01(p.feather));
}

// ── El calor ────────────────────────────────────────────────────────────────

void saberHeatColor(float t, float* rgb) {
    if (!rgb) return;
    const float v = clamp01(t);
    // Cuatro paradas: rojo profundo → rojo vivo → naranja → blanco.
    struct Stop { float t, r, g, b; };
    static constexpr Stop kStops[4] = {
        {0.00f, 0.22f, 0.02f, 0.00f},
        {0.35f, 0.95f, 0.16f, 0.02f},
        {0.70f, 1.00f, 0.62f, 0.10f},
        {1.00f, 1.00f, 0.96f, 0.78f},
    };
    int i = 0;
    while (i < 2 && v > kStops[i + 1].t) ++i;
    const Stop& a = kStops[i];
    const Stop& b = kStops[i + 1];
    const float k = (v <= a.t) ? 0.f : (v - a.t) / std::max(1e-6f, b.t - a.t);
    rgb[0] = a.r + (b.r - a.r) * k;
    rgb[1] = a.g + (b.g - a.g) * k;
    rgb[2] = a.b + (b.b - a.b) * k;
}

// ── El perfil de la hoja ────────────────────────────────────────────────────

SaberSample saberBladeProfile(float coreValue, float beamValue, float bladeSide,
                              float heatSide, const LightSaberParams& p, const HeatParams& h) {
    SaberSample s;
    const float beam = clamp01(beamValue);
    const float core = clamp01(coreValue);

    // La hoja: el trazo engordado, con el filo inclinado hacia el lado pedido.
    const float tilt = 0.75f + 0.25f * (0.5f + 0.5f * std::clamp(bladeSide, -1.f, 1.f));
    s.blade = std::max(beam * tilt, core);

    // El calor: una banda sobre el valor de la hoja (el borde de la hoja es
    // donde el valor cae de 1 a 0; el centro de la banda lo da `center`).
    const float pos = clamp01(h.center);
    // Un borde más difuminado (el "softness") ensancha la banda de calor.
    const float width = (0.04f + 0.46f * clamp01(h.spread)) * (1.f + 0.5f * clamp01(p.softness));
    const float d = std::fabs(beam - pos) / width;
    const float band = 1.f - smooth01(d);
    const float sideHeat = 0.35f + 0.65f * (0.5f + 0.5f * std::clamp(heatSide, -1.f, 1.f));
    const float amount = clamp01(h.amount);
    // Sin calor, la hoja es blanca; con calor, el cuerpo se tiñe y el filo
    // arde.
    s.heat = 1.f + (band * sideHeat - 1.f) * amount;
    return s;
}

} // namespace dcore
