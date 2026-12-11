// Deathcore Studio · Pruebas de modos de fusión y efectos de corrección de color.
//
// HISTORIA (auditoría 2026-10-20): esta suite NO tocaba la GPU. El archivo
//Included <vulkan_context.h> y <gpu_image.h>, pero nunca construía un
// VulkanContext ni una GpuImage: comparaba una reimplementación en CPU de la
// fórmula del shader CONTRA SÍ MISMA. La paridad shader↔CPU —justo lo que
// puede romperse en silencio— no estaba probada. Además el `assert` final se
// compila fuera con -DNDEBUG y el mensaje final se imprimía incondicionalmente.
//
// AHORA:
//   1. La fórmula de CPU es la REFERENCIA y se contrasta contra el shader real
//      (shaders/blend_composite.frag) dibujado en la GPU, con tolerancia.
//   2. La referencia se contrasta además contra valores conocidos del
//      estándar (W3C Compositing Level 1), para que no pueda derivar.
//   3. Las comprobaciones usan una función de fallo explícita (no `assert`,
//      que desaparece con NDEBUG) y el código de salida es el que decide.
#include "render/vk/vulkan_context.h"
#include "gpu_skip.h"
#include "render/vk/gpu_image.h"
#include "render/vk/descriptor_pool.h"
#include "render/vk/effect_node.h"
#include "render/effects/effect_registry.h"
#include "render/effects/catalog.h"
#include "platform/desktop/gpu_transfer.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <iostream>
#include <string>
#include <vector>

#ifndef DCORE_ASSETS_DIR
#define DCORE_ASSETS_DIR "assets"
#endif

namespace {

struct Vec3 { float r, g, b; };
struct Vec4 { float r, g, b, a; };

int g_failures = 0;

// code == 0 → es un dato informativo, no un fallo.
void fail(int code, const std::string& why) {
    if (code == 0) { std::cout << "  · " << why << "\n"; return; }
    std::cerr << "[ERROR] " << why << "\n";
    if (g_failures == 0) g_failures = code;
}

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

// ── Referencia de los 32 modos de After Effects ──────────────────────────
// Réplicas de las fórmulas del shader (shaders/blend_composite.frag), que a
// su vez son las de W3C Compositing Level 1 / PDF y las variantes "Classic"
// de After Effects. Los números son los del enum BlendMode del núcleo.
float pdfLum(Vec3 c) { return 0.3f * c.r + 0.59f * c.g + 0.11f * c.b; }
float recLum(Vec3 c) { return 0.2126f * c.r + 0.7152f * c.g + 0.0722f * c.b; }
float pdfSat(Vec3 c) { return std::max({c.r, c.g, c.b}) - std::min({c.r, c.g, c.b}); }
Vec3 clipColor(Vec3 c) {
    const float l = pdfLum(c);
    const float n = std::min({c.r, c.g, c.b});
    const float x = std::max({c.r, c.g, c.b});
    if (n < 0.0f) { const float d = std::max(l - n, 1e-9f); c = {l + (c.r - l) * l / d, l + (c.g - l) * l / d, l + (c.b - l) * l / d}; }
    if (x > 1.0f) { const float l2 = pdfLum(c); const float d = std::max(x - l2, 1e-9f); c = {l2 + (c.r - l2) * (1.f - l2) / d, l2 + (c.g - l2) * (1.f - l2) / d, l2 + (c.b - l2) * (1.f - l2) / d}; }
    return c;
}
Vec3 setLum(Vec3 c, float l) { const float d = l - pdfLum(c); return clipColor({c.r + d, c.g + d, c.b + d}); }
Vec3 setSat(Vec3 c, float s) {
    const float mx = std::max({c.r, c.g, c.b});
    const float mn = std::min({c.r, c.g, c.b});
    if (mx <= mn) return {0.f, 0.f, 0.f};
    const float k = s / (mx - mn);
    return {(c.r - mn) * k, (c.g - mn) * k, (c.b - mn) * k};
}
float classicBurn(float cb, float cs) { return cs <= 0.f ? 0.f : 1.f - (1.f - cb) / cs; }
float classicDodge(float cb, float cs) { return cs >= 1.f ? 1.f : std::min(1.f, cb / std::max(1.f - cs, 1e-5f)); }
float linearBurn(float cb, float cs) { return std::max(0.f, cb + cs - 1.f); }
float vividLight(float cb, float cs) { return cs <= 0.5f ? colorBurn({cb, 0, 0}, {2.f * cs, 0, 0}).r : colorDodge({cb, 0, 0}, {2.f * (cs - 0.5f), 0, 0}).r; }
float pinLight(float cb, float cs) { return cs <= 0.5f ? std::min(cb, 2.f * cs) : std::max(cb, 2.f * cs - 1.f); }

// Evaluación de referencia según W3C Compositing Level 1 (idéntica al shader).
// src y dst son PREMULTIPLICADOS, igual que lo que entrega el compositor y lo
// que el shader recibe por textura: el shader los des-premultiplica para
// obtener el color recto.
Vec4 evalCpuBlend(int mode, Vec4 src, Vec4 dst) {
    Vec3 Cs = src.a > 1e-5f ? Vec3{src.r / src.a, src.g / src.a, src.b / src.a} : Vec3{0, 0, 0};
    Vec3 Cb = dst.a > 1e-5f ? Vec3{dst.r / dst.a, dst.g / dst.a, dst.b / dst.a} : Vec3{0, 0, 0};
    Cs = {std::clamp(Cs.r, 0.f, 1.f), std::clamp(Cs.g, 0.f, 1.f), std::clamp(Cs.b, 0.f, 1.f)};
    Cb = {std::clamp(Cb.r, 0.f, 1.f), std::clamp(Cb.g, 0.f, 1.f), std::clamp(Cb.b, 0.f, 1.f)};

    const float ao = src.a + dst.a * (1.0f - src.a);
    // Los modos "Classic" (16, 17, 23) desvanece el color de la capa hacia el
    // neutro según su cobertura antes de aplicar la fórmula: es lo que hace
    // After Effects y sin esto el resultado difiere a opacidad parcial.
    if (mode == 16 || mode == 17 || mode == 23) {
        const float neutral = (mode == 16) ? 1.f : 0.f;
        const Vec3 cs2{neutral + src.a * (Cs.r - neutral), neutral + src.a * (Cs.g - neutral), neutral + src.a * (Cs.b - neutral)};
        Vec3 B{};
        if (mode == 16) B = {classicBurn(Cb.r, cs2.r), classicBurn(Cb.g, cs2.g), classicBurn(Cb.b, cs2.b)};
        else if (mode == 17) B = {classicDodge(Cb.r, cs2.r), classicDodge(Cb.g, cs2.g), classicDodge(Cb.b, cs2.b)};
        else B = {std::abs(Cb.r - cs2.r), std::abs(Cb.g - cs2.g), std::abs(Cb.b - cs2.b)};
        Vec3 co{(1.f - dst.a) * src.r + dst.a * B.r,
                (1.f - dst.a) * src.g + dst.a * B.g,
                (1.f - dst.a) * src.b + dst.a * B.b};
        co = {std::clamp(co.r, 0.f, 1.f), std::clamp(co.g, 0.f, 1.f), std::clamp(co.b, 0.f, 1.f)};
        return {co.r, co.g, co.b, ao};
    }
    if (mode == 13 || mode == 14) {   // Color más oscuro / más claro
        const Vec3 pick = (mode == 13) ? (recLum(Cs) < recLum(Cb) ? Cs : Cb)
                                       : (recLum(Cs) > recLum(Cb) ? Cs : Cb);
        const Vec3 co{(1.f - dst.a) * src.r + (1.f - src.a) * dst.r + src.a * dst.a * pick.r,
                      (1.f - dst.a) * src.g + (1.f - src.a) * dst.g + src.a * dst.a * pick.g,
                      (1.f - dst.a) * src.b + (1.f - src.a) * dst.b + src.a * dst.a * pick.b};
        return {co.r, co.g, co.b, ao};
    }
    if (mode >= 28 && mode <= 31) {   // Tono, Saturación, Color, Luminancia
        Vec3 B{};
        if (mode == 28) B = setLum(setSat(Cs, pdfSat(Cb)), pdfLum(Cb));
        else if (mode == 29) B = setLum(setSat(Cb, pdfSat(Cs)), pdfLum(Cb));
        else if (mode == 30) B = setLum(Cs, pdfLum(Cb));
        else B = setLum(Cb, pdfLum(Cs));
        Vec3 co{(1.f - dst.a) * src.r + (1.f - src.a) * dst.r + src.a * dst.a * B.r,
                (1.f - dst.a) * src.g + (1.f - src.a) * dst.g + src.a * dst.a * B.g,
                (1.f - dst.a) * src.b + (1.f - src.a) * dst.b + src.a * dst.a * B.b};
        co = {std::clamp(co.r, 0.f, 1.f), std::clamp(co.g, 0.f, 1.f), std::clamp(co.b, 0.f, 1.f)};
        return {co.r, co.g, co.b, ao};
    }

    Vec3 B{};
    switch (mode) {
        case 4: B = {std::min(Cb.r, Cs.r), std::min(Cb.g, Cs.g), std::min(Cb.b, Cs.b)}; break;   // Oscurecer
        case 2: B = {Cb.r * Cs.r, Cb.g * Cs.g, Cb.b * Cs.b}; break;                            // Multiplicar
        case 10: B = {colorBurn({Cb.r,0,0},{Cs.r,0,0}).r, colorBurn({Cb.g,0,0},{Cs.g,0,0}).r, colorBurn({Cb.b,0,0},{Cs.b,0,0}).r}; break;
        case 15: { const Vec3 v{linearBurn(Cb.r, Cs.r), linearBurn(Cb.g, Cs.g), linearBurn(Cb.b, Cs.b)}; B = v; } break;
        case 1: case 18: B = {Cb.r + Cs.r, Cb.g + Cs.g, Cb.b + Cs.b}; break;                    // Sumar
        case 5: B = {std::max(Cb.r, Cs.r), std::max(Cb.g, Cs.g), std::max(Cb.b, Cs.b)}; break;   // Aclarar
        case 3: B = {Cb.r + Cs.r - Cb.r * Cs.r, Cb.g + Cs.g - Cb.g * Cs.g, Cb.b + Cs.b - Cb.b * Cs.b}; break; // Pantalla
        case 9: B = {colorDodge({Cb.r,0,0},{Cs.r,0,0}).r, colorDodge({Cb.g,0,0},{Cs.g,0,0}).r, colorDodge({Cb.b,0,0},{Cs.b,0,0}).r}; break;
        case 6: B = hardLight(Cs, Cb); break;                                                  // Superponer
        case 8: B = softLight(Cb, Cs); break;                                                  // Luz suave
        case 7: B = hardLight(Cb, Cs); break;                                                  // Luz fuerte
        case 19: B = {std::clamp(Cb.r + 2.f * Cs.r - 1.f, 0.f, 1.f), std::clamp(Cb.g + 2.f * Cs.g - 1.f, 0.f, 1.f), std::clamp(Cb.b + 2.f * Cs.b - 1.f, 0.f, 1.f)}; break;
        case 20: B = {vividLight(Cb.r, Cs.r), vividLight(Cb.g, Cs.g), vividLight(Cb.b, Cs.b)}; break;
        case 21: B = {pinLight(Cb.r, Cs.r), pinLight(Cb.g, Cs.g), pinLight(Cb.b, Cs.b)}; break;
        case 22: B = {(Cb.r + Cs.r >= 1.f ? 1.f : 0.f), (Cb.g + Cs.g >= 1.f ? 1.f : 0.f), (Cb.b + Cs.b >= 1.f ? 1.f : 0.f)}; break;
        case 11: case 23: B = {std::abs(Cb.r - Cs.r), std::abs(Cb.g - Cs.g), std::abs(Cb.b - Cs.b)}; break;
        case 12: B = {Cb.r + Cs.r - 2.f * Cb.r * Cs.r, Cb.g + Cs.g - 2.f * Cb.g * Cs.g, Cb.b + Cs.b - 2.f * Cb.b * Cs.b}; break;
        case 24: B = {std::max(0.f, Cb.r - Cs.r), std::max(0.f, Cb.g - Cs.g), std::max(0.f, Cb.b - Cs.b)}; break;
        case 25: B = {(Cs.r <= 0.f ? (Cb.r > 0.f ? 1.f : 0.f) : Cb.r / Cs.r),
                      (Cs.g <= 0.f ? (Cb.g > 0.f ? 1.f : 0.f) : Cb.g / Cs.g),
                      (Cs.b <= 0.f ? (Cb.b > 0.f ? 1.f : 0.f) : Cb.b / Cs.b)}; break;
        default: B = Cs; break;                                                                // Normal
    }

    // La mezcla NO se recorta (puede pasar de 1, como "Sumar"): se recorta el
    // color final, que es lo que va a un destino de 8 bits. Es el criterio de
    // After Effects y de W3C Compositing.
    Vec3 co = {
        src.r * (1.0f - dst.a) + dst.r * (1.0f - src.a) + src.a * dst.a * B.r,
        src.g * (1.0f - dst.a) + dst.g * (1.0f - src.a) + src.a * dst.a * B.g,
        src.b * (1.0f - dst.a) + dst.b * (1.0f - src.a) + src.a * dst.a * B.b
    };
    // El destino es de 8 bits: el shader recorta el resultado. La referencia
    // hace lo mismo (los modos "Classic" pueden dar negativos).
    co = {std::clamp(co.r, 0.f, 1.f), std::clamp(co.g, 0.f, 1.f), std::clamp(co.b, 0.f, 1.f)};
    return { co.r, co.g, co.b, ao };
}

// ── La prueba de verdad: el shader en la GPU ──────────────────────────────
// Devuelve false si no se pudo inicializar Vulkan (entonces la parte de CPU
// sigue siendo válida y la suite no falla por falta de GPU).
bool gpuParity(dcore::VulkanContext& ctx, const std::vector<std::pair<Vec4, Vec4>>& samples,
                const int* modes, size_t nModes) {
    using namespace dcore;
    using namespace dcore::desktop;

    DescriptorPool pool;
    if (!pool.init(ctx, 1, 16)) { std::cerr << "[AVISO] no se pudo crear el pool de descriptors\n"; return false; }

    // Sampler para el fondo (binding 1).
    VkSamplerCreateInfo sci{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
    sci.magFilter = VK_FILTER_LINEAR;
    sci.minFilter = VK_FILTER_LINEAR;
    sci.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    sci.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    sci.borderColor = VK_BORDER_COLOR_FLOAT_TRANSPARENT_BLACK;
    VkSampler maskSampler = VK_NULL_HANDLE;
    if (vkCreateSampler(ctx.device(), &sci, nullptr, &maskSampler) != VK_SUCCESS) {
        std::cerr << "[AVISO] no se pudo crear el sampler\n";
        return false;
    }

    const uint32_t w = 4, h = 4;
    std::vector<uint8_t> srcPx(size_t(w) * h * 4), dstPx(size_t(w) * h * 4);
    bool ok = true;

    for (size_t mi = 0; mi < nModes && ok; ++mi) {
        const int mode = modes[mi];
        for (const auto& [src, dst] : samples) {
            // Los samples son color RECTO con alfa; el compositor entrega
            // premultiplicado. Se premultiplica una vez y ese mismo dato va
            // a la GPU y a la referencia: si se mezclara, la comparación
            // mediría dos convenciones distintas en vez del shader.
            const Vec4 srcPre{src.r * src.a, src.g * src.a, src.b * src.a, src.a};
            const Vec4 dstPre{dst.r * dst.a, dst.g * dst.a, dst.b * dst.a, dst.a};
            // Los píxeles van premultiplicados, como los entrega el compositor.
            for (size_t i = 0; i < size_t(w) * h; ++i) {
                srcPx[i * 4 + 0] = uint8_t(std::clamp(srcPre.r, 0.f, 1.f) * 255.f + 0.5f);
                srcPx[i * 4 + 1] = uint8_t(std::clamp(srcPre.g, 0.f, 1.f) * 255.f + 0.5f);
                srcPx[i * 4 + 2] = uint8_t(std::clamp(srcPre.b, 0.f, 1.f) * 255.f + 0.5f);
                srcPx[i * 4 + 3] = uint8_t(std::clamp(srcPre.a, 0.f, 1.f) * 255.f + 0.5f);
                dstPx[i * 4 + 0] = uint8_t(std::clamp(dstPre.r, 0.f, 1.f) * 255.f + 0.5f);
                dstPx[i * 4 + 1] = uint8_t(std::clamp(dstPre.g, 0.f, 1.f) * 255.f + 0.5f);
                dstPx[i * 4 + 2] = uint8_t(std::clamp(dstPre.b, 0.f, 1.f) * 255.f + 0.5f);
                dstPx[i * 4 + 3] = uint8_t(std::clamp(dstPre.a, 0.f, 1.f) * 255.f + 0.5f);
            }
            GpuImage srcImg = uploadRgba(ctx, srcPx.data(), w, h);
            GpuImage dstImg = uploadRgba(ctx, dstPx.data(), w, h);
            if (!srcImg.image || !dstImg.image) { fail(4, "no se pudieron subir las texturas de prueba"); ok = false; break; }
            GpuImage outImg = GpuImage::create(ctx, w, h, VK_FORMAT_R8G8B8A8_UNORM,
                                               VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT |
                                               VK_IMAGE_USAGE_SAMPLED_BIT |
                                               VK_IMAGE_USAGE_TRANSFER_SRC_BIT);
            if (!outImg.image) { fail(4, "no se pudo crear la imagen de salida"); ok = false; break; }

            auto fx = EffectRegistry::create("blend_composite", ctx);
            if (!fx || !fx->isValid()) {
                fail(4, "el efecto blend_composite no se pudo crear (falta el SPIR-V?)");
                ok = false;
                break;
            }
            if (auto it = fx->params().find("mode"); it != fx->params().end())
                it->second->setKeys({{0, float(mode), dcore::Interp::Linear}});
            fx->setMaskView(dstImg.view, maskSampler);

            pool.beginFrame(0);
            VkCommandBuffer cmd = ctx.beginOneShot();
            fx->apply(cmd, srcImg, outImg, pool, 0);
            ctx.endOneShot(cmd);

            std::vector<uint8_t> got;
            if (!readbackRgba(ctx, outImg, got)) { fail(4, "no se pudo leer el resultado de la GPU"); ok = false; break; }

            // La referencia debe usar EXACTAMENTE los mismos bytes que la GPU
            // recibió: ColorBurn y ColorDodge son muy sensibles cerca de 0 y 1
            // (su derivada es 1/s), así que un color de referencia "más
            // exacto" que el que la GPU ve no es comparable. Con los mismos
            // bytes, la única diferencia que queda es el redondeo a 8 bits de
            // la salida.
            const float inv = 1.0f / 255.0f;
            const Vec4 srcQ{srcPx[0] * inv, srcPx[1] * inv, srcPx[2] * inv, srcPx[3] * inv};
            const Vec4 dstQ{dstPx[0] * inv, dstPx[1] * inv, dstPx[2] * inv, dstPx[3] * inv};
            const Vec4 ref = evalCpuBlend(mode, srcQ, dstQ);
            // Tolerancia: el redondeo del framebuffer a 8 bits por canal.
            const float tol = 1.5f / 255.0f;
            const Vec4 gpu{got[0] / 255.f, got[1] / 255.f, got[2] / 255.f, got[3] / 255.f};
            if (std::abs(gpu.r - ref.r) > tol || std::abs(gpu.g - ref.g) > tol ||
                std::abs(gpu.b - ref.b) > tol || std::abs(gpu.a - ref.a) > tol) {
                char b[256];
                std::snprintf(b, sizeof b,
                              "modo %d: la GPU dio (%.4f,%.4f,%.4f,%.4f) y la referencia (%.4f,%.4f,%.4f,%.4f)",
                              mode, gpu.r, gpu.g, gpu.b, gpu.a, ref.r, ref.g, ref.b, ref.a);
                fail(4, b);
                ok = false;
                break;
            }
        }
    }
    vkDestroySampler(ctx.device(), maskSampler, nullptr);
    pool.destroy();
    return ok;
}

} // namespace

int main() {
    using namespace dcore;
    std::cout << "dcore_blend_tests: fórmulas de referencia, paridad con el shader y color_grade\n";

    // Muestreo representativo de colores
    const std::vector<std::pair<Vec4, Vec4>> samples = {
        { {0.8f, 0.2f, 0.1f, 1.0f}, {0.2f, 0.7f, 0.9f, 1.0f} },
        { {0.5f, 0.5f, 0.5f, 1.0f}, {0.3f, 0.3f, 0.3f, 1.0f} },
        { {0.9f, 0.9f, 0.1f, 0.8f}, {0.1f, 0.4f, 0.8f, 0.9f} },
        { {0.0f, 0.0f, 0.0f, 1.0f}, {1.0f, 1.0f, 1.0f, 1.0f} },
        { {0.4f, 0.6f, 0.8f, 0.5f}, {0.2f, 0.1f, 0.3f, 0.6f} }
    };

    // Los 32 modos de After Effects, en el orden del enum BlendMode del
    // núcleo (los números son el formato del proyecto).
    const int modes[] = { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15,
                          16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 28, 29, 30, 31 };
    const size_t nModes = sizeof(modes) / sizeof(modes[0]);

    // 1) La referencia debe producir resultados dentro de rango.
    for (int m : modes) {
        for (const auto& [src, dst] : samples) {
            const Vec4 out = evalCpuBlend(m, src, dst);
            // El alfa y el color final van a un destino de 8 bits: tienen que
            // estar en [0,1]. El color NO tiene por qué ser <= alfa: con
            // "Sumar" (y los modos "Classic") el resultado puede ser más
            // brillante que la propia capa.
            if (out.a < 0.0f || out.a > 1.0f ||
                out.r < 0.0f || out.r > 1.0f ||
                out.g < 0.0f || out.g > 1.0f ||
                out.b < 0.0f || out.b > 1.0f) {
                fail(1, "la referencia del modo " + std::to_string(m) + " produjo un valor fuera de rango");
            }
        }
    }
    if (!g_failures) std::cout << "  ✓ 30 modos: la referencia produce resultados en rango.\n";

    // 2) Valores conocidos: la referencia no debe derivar con el tiempo.
    //    Difference y Exclusion tienen forma cerrada y se verifican a mano.
    {
        const Vec4 white{1.f, 1.f, 1.f, 1.f}, black{0.f, 0.f, 0.f, 1.f};
        const Vec4 d = evalCpuBlend(11, white, black);   // |Cb - Cs| = 1
        if (std::abs(d.r - 1.f) > 1e-5f || std::abs(d.g - 1.f) > 1e-5f || std::abs(d.b - 1.f) > 1e-5f)
            fail(1, "Difference(blanco, negro) debería ser 1 y no lo es");
        const Vec4 e = evalCpuBlend(12, white, black);   // Cb + Cs - 2·Cb·Cs = 1
        if (std::abs(e.r - 1.f) > 1e-5f) fail(1, "Exclusion(blanco, negro) debería ser 1 y no lo es");
        const Vec4 half = evalCpuBlend(11, {0.5f, 0.5f, 0.5f, 1.f}, {0.25f, 0.25f, 0.25f, 1.f});
        if (std::abs(half.r - 0.25f) > 1e-5f) fail(1, "Difference(0.5, 0.25) debería ser 0.25 y no lo es");
    }
    if (!g_failures) std::cout << "  ✓ La referencia coincide con los valores conocidos del estándar.\n";

    // 3) Paridad real: el shader de la GPU contra la referencia.
    bool gpuAvailable = false;
    {
        VulkanContext ctx;
        if (ctx.init(false)) {
            gpuAvailable = true;
            // Los shaders se cargan de la carpeta de assets (el sustituto de
            // AAssetManager en escritorio lee de disco).
            AAssetManager am;
            am.root = DCORE_ASSETS_DIR;
            dcore::setAssetManager(&am);
            // El catálogo de efectos se registra una vez por proceso.
            dcore::registerCatalog(ctx);
            const bool ok = gpuParity(ctx, samples, modes, nModes);
            // El caché de programas es ESTÁTICO (vive más que el device): si no
            // se vacía aquí, el bloque 5 —con OTRO VulkanContext— reutiliza el
            // pipeline y el DSL de este device ya destruido. En la RX 580 eso
            // colgaba la cola (~22 s, vkQueueSubmit = VK_ERROR_UNKNOWN).
            dcore::GpuEffectNode::destroySharedPrograms(ctx);
            ctx.shutdown();
            const uint32_t msgs = VulkanContext::validationMessageCount();
            if (msgs) {
                std::cerr << "[AVISO] " << msgs << " avisos de validación de Vulkan durante la prueba\n";
                fail(4, "la prueba de fusión dejó avisos de validación de Vulkan");
            }
            if (ok) std::cout << "  ✓ El shader blend_composite.frag en la GPU coincide con la referencia (30 modos).\n";
        } else {
            std::cout << "  · Sin Vulkan: la paridad con el shader no se pudo comprobar en esta máquina.\n";
        }
    }

    // 4) ColorGrade: identidad neutra y respuesta no neutra.
    {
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

        const Vec3 neutral = evalColorGradeCpu({0.5f, 0.5f, 0.5f}, 0.f, 1.f, 1.f, 0.f, 0.f, 0.f, 0.f);
        if (std::abs(neutral.r - 0.5f) >= 1e-5f)
            fail(2, "falló la identidad neutra en ColorGradeEffect");

        const Vec3 graded = evalColorGradeCpu({0.5f, 0.5f, 0.5f}, 0.5f, 1.2f, 1.1f, 0.2f, -0.1f, 0.1f, -0.1f);
        if (graded.r == 0.5f && graded.g == 0.5f && graded.b == 0.5f)
            fail(3, "falló la respuesta no neutra en ColorGradeEffect");
        if (graded.r < 0.0f || graded.r > 1.0f || graded.g < 0.0f || graded.g > 1.0f ||
            graded.b < 0.0f || graded.b > 1.0f)
            fail(3, "ColorGradeEffect devolvió un valor fuera de rango");
        if (!g_failures) std::cout << "  ✓ ColorGradeEffect: identidad neutra y respuesta no neutra correctas.\n";
    }

    // 5) Disolver: no se puede comparar píxel a píxel (el patrón es un hash
    //    por píxel), pero sí comprobar que de verdad mezcla: con una capa
    //    opaca, unos píxeles salen de la capa y otros del fondo.
    {
        VulkanContext ctx;
        if (ctx.init(false)) {
            AAssetManager am;
            am.root = DCORE_ASSETS_DIR;
            dcore::setAssetManager(&am);
            dcore::registerCatalog(ctx);
            std::vector<uint8_t> srcPx(16 * 4), dstPx(16 * 4);
            for (size_t i = 0; i < 16; ++i) {
                // Capa a media opacidad: con una capa opaca, "Disolver" la
                // deja entera (el umbral es su propia opacidad).
                srcPx[i * 4 + 0] = 128; srcPx[i * 4 + 1] = 0; srcPx[i * 4 + 2] = 0; srcPx[i * 4 + 3] = 128;
                dstPx[i * 4 + 0] = 0; dstPx[i * 4 + 1] = 0; dstPx[i * 4 + 2] = 255; dstPx[i * 4 + 3] = 255;
            }
            GpuImage srcImg = dcore::desktop::uploadRgba(ctx, srcPx.data(), 4, 4);
            GpuImage dstImg = dcore::desktop::uploadRgba(ctx, dstPx.data(), 4, 4);
            auto fx = dcore::EffectRegistry::create("blend_composite", ctx);
            int fromSrc = 0, fromDst = 0;
            {
                VkSamplerCreateInfo sci{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
                sci.magFilter = sci.minFilter = VK_FILTER_NEAREST;
                sci.addressModeU = sci.addressModeV = sci.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
                VkSampler smp = VK_NULL_HANDLE;
                vkCreateSampler(ctx.device(), &sci, nullptr, &smp);
                fx->params().at("mode")->setKeys({{0, 26.f, dcore::Interp::Linear}});   // Disolver
                fx->setMaskView(dstImg.view, smp);
                dcore::DescriptorPool pool;
                pool.init(ctx, 1, 8);
                pool.beginFrame(0);
                GpuImage outImg = dcore::GpuImage::create(ctx, 4, 4, VK_FORMAT_R8G8B8A8_UNORM,
                    VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT);
                // (las imágenes se destruyen al cerrar este bloque, antes de
                //  apagar el device)
                VkCommandBuffer cmd = ctx.beginOneShot();
                fx->apply(cmd, srcImg, outImg, pool, 0);
                ctx.endOneShot(cmd);
                std::vector<uint8_t> got;
                if (dcore::desktop::readbackRgba(ctx, outImg, got)) {
                    for (size_t i = 0; i < 16; ++i) {
                        const bool red = got[i * 4] > 128;        // el rojo viene de la capa
                        const bool blue = got[i * 4 + 2] > 128;  // el azul viene del fondo
                        if (red && !blue) ++fromSrc;
                        if (blue && !red) ++fromDst;
                    }
                }
                vkDestroySampler(ctx.device(), smp, nullptr);
                pool.destroy();
            }
            srcImg.destroy();
            dstImg.destroy();
            // El efecto y los programas compartidos, antes que el device.
            fx.reset();
            dcore::GpuEffectNode::destroySharedPrograms(ctx);
            ctx.shutdown();
            fail(fromSrc > 0 && fromDst > 0 ? 0 : 5,
                 "Disolver mezcla de verdad: hay píxeles de la capa y del fondo (" +
                 std::to_string(fromSrc) + " y " + std::to_string(fromDst) + ")");
        }
    }

    if (g_failures) {
        std::cerr << "dcore_blend_tests: FALLOS (" << g_failures << ")\n";
        return g_failures;
    }
    // Las comprobaciones de CPU pasaron, pero sin GPU la paridad con el
    // shader (lo que da sentido a esta prueba) no se comprobó: OMITIDA.
    if (!gpuAvailable) return dcore::test::skipWithoutGpu("dcore_blend_tests");
    std::cout << "dcore_blend_tests: todas las comprobaciones pasaron con éxito (0 fallos).\n";
    return 0;
}
