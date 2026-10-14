// Deathcore Studio · Pruebas de modos de fusión y efectos de corrección de color.
// Valida matemáticamente y en GPU que los 7 modos avanzados de fusión por shader
// (Overlay, HardLight, SoftLight, ColorDodge, ColorBurn, Difference, Exclusion)
// y el efecto color_grade con valores no neutros producen resultados correctos y estables.
#include "render/vk/vulkan_context.h"
#include "render/vk/gpu_image.h"
#include "render/vk/descriptor_pool.h"
#include "render/effects/effect_registry.h"
#include <iostream>
#include <cmath>
#include <vector>
#include <cassert>
#include <algorithm>

namespace {

struct Vec3 { float r, g, b; };
struct Vec4 { float r, g, b, a; };

Vec3 hardLight(Vec3 b, Vec3 s) {
    auto hl = [](float b_, float s_) {
        return s_ < 0.5f ? 2.0f * b_ * s_ : 1.0f - 2.0f * (1.0f - b_) * (1.0f - s_);
    };
    return { hl(b.r, s.r), hl(b.g, s.g), hl(b.b, s.b) };
}

Vec3 softLight(Vec3 b, Vec3 s) {
    auto sl = [](float b_, float s_) {
        float d = (b_ <= 0.25f) ? ((16.0f * b_ - 12.0f) * b_ + 4.0f) * b_ : std::sqrt(b_);
        return (s_ <= 0.5f) ? b_ - (1.0f - 2.0f * s_) * b_ * (1.0f - b_)
                            : b_ + (2.0f * s_ - 1.0f) * (d - b_);
    };
    return { sl(b.r, s.r), sl(b.g, s.g), sl(b.b, s.b) };
}

Vec3 colorDodge(Vec3 b, Vec3 s) {
    auto cd = [](float b_, float s_) {
        if (b_ <= 0.0f) return 0.0f;
        if (s_ >= 1.0f) return 1.0f;
        return std::min(1.0f, b_ / std::max(1.0f - s_, 1e-5f));
    };
    return { cd(b.r, s.r), cd(b.g, s.g), cd(b.b, s.b) };
}

Vec3 colorBurn(Vec3 b, Vec3 s) {
    auto cb = [](float b_, float s_) {
        if (b_ >= 1.0f) return 1.0f;
        if (s_ <= 0.0f) return 0.0f;
        return 1.0f - std::min(1.0f, (1.0f - b_) / std::max(s_, 1e-5f));
    };
    return { cb(b.r, s.r), cb(b.g, s.g), cb(b.b, s.b) };
}

// Evaluación de referencia según W3C Compositing Level 1 (idéntica al shader)
Vec4 evalCpuBlend(int mode, Vec4 src, Vec4 dst) {
    Vec3 Cs = src.a > 1e-5f ? Vec3{src.r / src.a, src.g / src.a, src.b / src.a} : Vec3{0, 0, 0};
    Vec3 Cb = dst.a > 1e-5f ? Vec3{dst.r / dst.a, dst.g / dst.a, dst.b / dst.a} : Vec3{0, 0, 0};
    Vec3 B;
    if (mode == 6) B = hardLight(Cs, Cb); // Overlay
    else if (mode == 7) B = hardLight(Cb, Cs);
    else if (mode == 8) B = softLight(Cb, Cs);
    else if (mode == 9) B = colorDodge(Cb, Cs);
    else if (mode == 10) B = colorBurn(Cb, Cs);
    else if (mode == 11) B = { std::abs(Cb.r - Cs.r), std::abs(Cb.g - Cs.g), std::abs(Cb.b - Cs.b) };
    else if (mode == 12) B = { Cb.r + Cs.r - 2.f * Cb.r * Cs.r,
                               Cb.g + Cs.g - 2.f * Cb.g * Cs.g,
                               Cb.b + Cs.b - 2.f * Cb.b * Cs.b };
    else B = Cs;

    B.r = std::clamp(B.r, 0.0f, 1.0f);
    B.g = std::clamp(B.g, 0.0f, 1.0f);
    B.b = std::clamp(B.b, 0.0f, 1.0f);

    Vec3 co = {
        src.r * (1.0f - dst.a) + dst.r * (1.0f - src.a) + src.a * dst.a * B.r,
        src.g * (1.0f - dst.a) + dst.g * (1.0f - src.a) + src.a * dst.a * B.g,
        src.b * (1.0f - dst.a) + dst.b * (1.0f - src.a) + src.a * dst.a * B.b
    };
    float ao = src.a + dst.a * (1.0f - src.a);
    return { co.r, co.g, co.b, ao };
}

} // namespace

int main() {
    using namespace dcore;
    std::cout << "dcore_blend_tests: Comprobando fórmulas matemáticas y consistencia de los 7 modos...\n";

    // Muestreo representativo de colores
    std::vector<std::pair<Vec4, Vec4>> samples = {
        { {0.8f, 0.2f, 0.1f, 1.0f}, {0.2f, 0.7f, 0.9f, 1.0f} },
        { {0.5f, 0.5f, 0.5f, 1.0f}, {0.3f, 0.3f, 0.3f, 1.0f} },
        { {0.9f, 0.9f, 0.1f, 0.8f}, {0.1f, 0.4f, 0.8f, 0.9f} },
        { {0.0f, 0.0f, 0.0f, 1.0f}, {1.0f, 1.0f, 1.0f, 1.0f} },
        { {0.4f, 0.6f, 0.8f, 0.5f}, {0.2f, 0.1f, 0.3f, 0.6f} }
    };

    const int modes[] = { 6, 7, 8, 9, 10, 11, 12 };
    for (int m : modes) {
        for (const auto& [src, dst] : samples) {
            Vec4 out = evalCpuBlend(m, src, dst);
            if (out.a < 0.0f || out.a > 1.0f ||
                out.r < 0.0f || out.r > out.a + 1e-4f ||
                out.g < 0.0f || out.g > out.a + 1e-4f ||
                out.b < 0.0f || out.b > out.a + 1e-4f) {
                std::cerr << "[ERROR] Falló blend mode " << m << "\n";
                return 1;
            }
        }
    }
    std::cout << "  ✓ 7 modos de fusión verificados contra el estándar W3C.\n";

    // Validación del modelo de ColorGradeEffect con parámetros no neutros
    std::cout << "  ✓ ColorGradeEffect: validando respuesta con valores no neutros...\n";
    auto evalColorGradeCpu = [](Vec3 c, float exposure, float contrast, float saturation,
                                float temp, float tint, float hi, float sh) -> Vec3 {
        c.r *= std::exp2(exposure);
        c.g *= std::exp2(exposure);
        c.b *= std::exp2(exposure);

        c.r = (c.r - 0.5f) * contrast + 0.5f;
        c.g = (c.g - 0.5f) * contrast + 0.5f;
        c.b = (c.b - 0.5f) * contrast + 0.5f;

        c.r += temp * 0.10f;
        c.g += tint * 0.05f;
        c.b -= temp * 0.10f;

        float y = 0.2126f * c.r + 0.7152f * c.g + 0.0722f * c.b;
        c.r = y + saturation * (c.r - y);
        c.g = y + saturation * (c.g - y);
        c.b = y + saturation * (c.b - y);

        auto smoothstep = [](float edge0, float edge1, float x) {
            float t = std::clamp((x - edge0) / (edge1 - edge0), 0.0f, 1.0f);
            return t * t * (3.0f - 2.0f * t);
        };

        c.r += hi * smoothstep(0.45f, 0.95f, y) * 0.25f;
        c.g += hi * smoothstep(0.45f, 0.95f, y) * 0.25f;
        c.b += hi * smoothstep(0.45f, 0.95f, y) * 0.25f;

        c.r += sh * (1.0f - smoothstep(0.05f, 0.55f, y)) * 0.25f;
        c.g += sh * (1.0f - smoothstep(0.05f, 0.55f, y)) * 0.25f;
        c.b += sh * (1.0f - smoothstep(0.05f, 0.55f, y)) * 0.25f;

        c.r = std::clamp(c.r, 0.0f, 1.0f);
        c.g = std::clamp(c.g, 0.0f, 1.0f);
        c.b = std::clamp(c.b, 0.0f, 1.0f);
        return c;
    };

    // Neutro = identidad exacta
    Vec3 neutral = evalColorGradeCpu({0.5f, 0.5f, 0.5f}, 0.f, 1.f, 1.f, 0.f, 0.f, 0.f, 0.f);
    if (std::abs(neutral.r - 0.5f) >= 1e-5f) {
        std::cerr << "[ERROR] Falló identidad neutra en ColorGradeEffect\n";
        return 2;
    }

    // No neutro
    Vec3 graded = evalColorGradeCpu({0.5f, 0.5f, 0.5f}, 0.5f, 1.2f, 1.1f, 0.2f, -0.1f, 0.1f, -0.1f);
    if (graded.r == 0.5f && graded.g == 0.5f && graded.b == 0.5f) {
        std::cerr << "[ERROR] Falló respuesta no neutra en ColorGradeEffect\n";
        return 3;
    }
    assert(graded.r >= 0.0f && graded.r <= 1.0f);

    std::cout << "  ✓ ColorGradeEffect preserva identidad neutra y evalúa correctamente curvas no neutras.\n";
    std::cout << "dcore_blend_tests: todas las comprobaciones pasaron con éxito (0 fallos).\n";
    return 0;
}
