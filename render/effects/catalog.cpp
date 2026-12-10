#include "catalog.h"
#include "mask_refine.h"
#include "dof_bokeh.h"
#include "deepglow2.h"
#include "saber.h"
#include "../../core/timeline/effect_factory.h"
#include "../../core/timeline/curves.h"
#include <android/log.h>
#include <algorithm>
#include <array>
#include <cstring>
#include <utility>

#define LOGW(...) __android_log_print(ANDROID_LOG_WARN, "DeathCore", __VA_ARGS__)

namespace dcore {

static AAssetManager* gAssets = nullptr;
void setAssetManager(AAssetManager* am) { gAssets = am; }
AAssetManager* assetManager() { return gAssets; }

std::vector<uint32_t> loadSpv(AAssetManager* am, const char* name) {
    if (!am || !name) return {};
    AAsset* a = AAssetManager_open(am, name, AASSET_MODE_BUFFER);
    if (!a) return {};
    const auto length = AAsset_getLength(a);
    if (length < 20 || length > 16 * 1024 * 1024 || length % 4 != 0) { AAsset_close(a); return {}; }
    std::vector<uint32_t> out(static_cast<size_t>(length) / 4);
    const int read = AAsset_read(a, out.data(), static_cast<size_t>(length));
    AAsset_close(a);
    if (read != length || out[0] != 0x07230203) return {};
    return out;
}

// ---- Efectos concretos ----

class ColorGradeEffect : public GpuEffectNode {
public:
    Property<float> exposure{0.f}, contrast{1.f}, saturation{1.f}, temperature{0.f};
    Property<float> tint{0.f}, highlights{0.f}, shadows{0.f};

    explicit ColorGradeEffect(VulkanContext& ctx) {
        init(ctx, "shaders/fullscreen.vert.spv", "shaders/color_grade.frag.spv",
             sizeof(Params), "color_grade");
        addParam("exposure", &exposure);
        addParam("contrast", &contrast);
        addParam("saturation", &saturation);
        addParam("temperature", &temperature);
        addParam("tint", &tint);
        addParam("highlights", &highlights);
        addParam("shadows", &shadows);
    }
    void fillParams(TimeUs t, void* out) override {
        auto* p = static_cast<Params*>(out);
        p->exposure = exposure.evaluate(t);     // orden de campos = orden GLSL (std430)
        p->contrast = contrast.evaluate(t);
        p->saturation = saturation.evaluate(t);
        p->temperature = temperature.evaluate(t);
        p->tint = tint.evaluate(t);
        p->highlights = highlights.evaluate(t);
        p->shadows = shadows.evaluate(t);
    }
private:
    struct Params { float exposure, contrast, saturation, temperature, tint, highlights, shadows; };
};

// HSL selectivo de 8 bandas (Rojo/Naranja/Amarillo/Verde/Cian/Azul/Violeta/
// Magenta), cada una con Tono/Saturación/Luz -100..100 — ver shaders/hsl.frag
// para el algoritmo (caída triangular ±45° sobre el matiz). 24 Property<float>
// individuales (no un array) porque Property/addParam trabajan por nombre —
// el patrón del resto del catálogo no soporta un array de N propiedades sin
// romper esa convención, y 24 named params es perfectamente manejable desde
// la UI (8 bandas × 3 sliders, igual que la referencia).
class HslEffect : public GpuEffectNode {
public:
    static constexpr const char* kBandNames[8] = {
        "red", "orange", "yellow", "green", "cyan", "blue", "violet", "magenta"
    };
    Property<float> hue[8], sat[8], light[8];

    explicit HslEffect(VulkanContext& ctx) {
        for (int i = 0; i < 8; i++) { hue[i] = Property<float>(0.f); sat[i] = Property<float>(0.f); light[i] = Property<float>(0.f); }
        init(ctx, "shaders/fullscreen.vert.spv", "shaders/hsl.frag.spv",
             sizeof(Params), "hsl");
        for (int i = 0; i < 8; i++) {
            addParam((std::string("hue_") + kBandNames[i]).c_str(), &hue[i]);
            addParam((std::string("sat_") + kBandNames[i]).c_str(), &sat[i]);
            addParam((std::string("light_") + kBandNames[i]).c_str(), &light[i]);
        }
    }
    void fillParams(TimeUs t, void* out) override {
        auto* p = static_cast<Params*>(out);
        for (int i = 0; i < 8; i++) {
            p->hue[i] = hue[i].evaluate(t);
            p->sat[i] = sat[i].evaluate(t);
            p->light[i] = light[i].evaluate(t);
        }
    }
private:
    struct Params { float hue[8]; float sat[8]; float light[8]; };
};

class VignetteEffect : public GpuEffectNode {
public:
    Property<float> intensity{0.5f}, smoothness{0.4f}, roundness{1.f};

    explicit VignetteEffect(VulkanContext& ctx) {
        init(ctx, "shaders/fullscreen.vert.spv", "shaders/vignette.frag.spv",
             sizeof(Params), "vignette");
        addParam("intensity", &intensity);
        addParam("smoothness", &smoothness);
        addParam("roundness", &roundness);
    }
    void fillParams(TimeUs t, void* out) override {
        auto* p = static_cast<Params*>(out);
        p->intensity = intensity.evaluate(t);
        p->smoothness = smoothness.evaluate(t);
        p->roundness = roundness.evaluate(t);
    }
private:
    struct Params { float intensity, smoothness, roundness; };
};

class RoundCornersEffect : public GpuEffectNode {
public:
    Property<float> radius{0.12f}, feather{0.004f};

    explicit RoundCornersEffect(VulkanContext& ctx) {
        init(ctx, "shaders/fullscreen.vert.spv", "shaders/round_corners.frag.spv",
             sizeof(Params), "round_corners");
        addParam("radius", &radius);
        addParam("feather", &feather);
    }
    void fillParams(TimeUs t, void* out) override {
        auto* p = static_cast<Params*>(out);
        p->radius = radius.evaluate(t);
        p->feather = feather.evaluate(t);
    }
private:
    struct Params { float radius, feather; };
};

class ChromaKeyEffect : public GpuEffectNode {
public:
    Property<float> keyR{0.f}, keyG{1.f}, keyB{0.f};
    Property<float> similarity{0.32f}, smoothness{0.08f}, spill{0.5f};

    explicit ChromaKeyEffect(VulkanContext& ctx) {
        init(ctx, "shaders/fullscreen.vert.spv", "shaders/chroma_key.frag.spv",
             sizeof(Params), "chroma_key");
        addParam("keyR", &keyR); addParam("keyG", &keyG); addParam("keyB", &keyB);
        addParam("similarity", &similarity);
        addParam("smoothness", &smoothness);
        addParam("spill", &spill);
    }
    void fillParams(TimeUs t, void* out) override {
        auto* p = static_cast<Params*>(out);
        // std430: vec3 se alinea a 16 bytes → keyColor[3] ocupa offsets 0-11,
        // _pad0 rellena 12-15, similarity empieza en offset 16.
        p->keyColor[0] = keyR.evaluate(t);
        p->keyColor[1] = keyG.evaluate(t);
        p->keyColor[2] = keyB.evaluate(t);
        p->similarity = similarity.evaluate(t);
        p->smoothness = smoothness.evaluate(t);
        p->spill = spill.evaluate(t);
    }
private:
    struct Params { float keyColor[3]; float _pad0 = 0.f; float similarity; float smoothness; float spill; };
};

// Blur separable: 2 pasadas (H, V) con scratch propio lazy-allocado
class BlurEffect : public GpuEffectNode {
public:
    Property<float> radius{2.f};

    explicit BlurEffect(VulkanContext& ctx) {
        init(ctx, "shaders/fullscreen.vert.spv", "shaders/gaussian_blur.frag.spv",
             sizeof(Params), "gaussian_blur");
        addParam("radius", &radius);
    }

    ~BlurEffect() override {
        if (scratch_.image != VK_NULL_HANDLE) scratch_.destroy();
    }

    void fillParams(TimeUs t, void* out) override { // pasada H por defecto
        auto* p = static_cast<Params*>(out);
        p->direction[0] = 1.f / scratchW_; p->direction[1] = 0.f;
        p->radius = radius.evaluate(t);
    }

    void apply(VkCommandBuffer cmd, GpuImage& in, GpuImage& out,
               DescriptorPool& pool, TimeUs t) override {
        if (!isValid()) { fallbackCopy(cmd, in, out); return; } // pipeline rota → passthrough
        if (!scratch_.image || scratch_.width != in.width || scratch_.height != in.height) {
            // El scratch tiene el formato de la imagen de entrada (RGBA8 o
            // RGBA16F si el espacio de trabajo es flotante).
            scratch_ = GpuImage::create(*ctx_, in.width, in.height,
                in.format != VK_FORMAT_UNDEFINED ? in.format : VK_FORMAT_R8G8B8A8_UNORM,
                VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT);
        }
        if (!scratch_.image) { fallbackCopy(cmd, in, out); return; } // OOM scratch → passthrough
        scratchW_ = float(in.width); scratchH_ = float(in.height);

        float r = radius.evaluate(t);
        Params h{{1.f / scratchW_, 0.f}, r};
        Params v{{0.f, 1.f / scratchH_}, r};
        pass(cmd, in,      scratch_, pool, h); // H
        pass(cmd, scratch_, out,     pool, v); // V
    }

private:
    struct Params { float direction[2]; float radius; };

    void pass(VkCommandBuffer cmd, GpuImage& in, GpuImage& out,
              DescriptorPool& pool, const Params& p) {
        VkDescriptorSet set = pool.alloc(prog_->dsl);
        if (set == VK_NULL_HANDLE) { fallbackCopy(cmd, in, out); return; } // pool agotado
        VkDescriptorImageInfo ii{prog_->sampler, in.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        VkWriteDescriptorSet w{};
        w.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        w.dstSet = set; w.dstBinding = 0; w.descriptorCount = 1;
        w.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        w.pImageInfo = &ii;
        vkUpdateDescriptorSets(ctx_->device(), 1, &w, 0, nullptr);

        in.transition(cmd, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        out.transition(cmd, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);

        VkRenderingAttachmentInfo att{};
        att.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
        att.imageView = out.view;
        att.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        att.loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        att.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        VkRenderingInfo ri{};
        ri.sType = VK_STRUCTURE_TYPE_RENDERING_INFO;
        ri.renderArea = {{0, 0}, {out.width, out.height}};
        ri.layerCount = 1; ri.colorAttachmentCount = 1; ri.pColorAttachments = &att;

        vkCmdBeginRendering(cmd, &ri);
        VkViewport vp{0, 0, float(out.width), float(out.height), 0.f, 1.f};
        vkCmdSetViewport(cmd, 0, 1, &vp);
        VkRect2D sc{{0, 0}, {out.width, out.height}};
        vkCmdSetScissor(cmd, 0, 1, &sc);
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, prog_->pipeline);
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, prog_->layout,
                                0, 1, &set, 0, nullptr);
        vkCmdPushConstants(cmd, prog_->layout, VK_SHADER_STAGE_FRAGMENT_BIT,
                           0, sizeof(Params), &p);
        vkCmdDraw(cmd, 3, 1, 0, 0);
        vkCmdEndRendering(cmd);
    }

    GpuImage scratch_;
    float scratchW_ = 1.f, scratchH_ = 1.f;
};

class BlackWhiteEffect : public GpuEffectNode {
public:
    Property<float> intensity{1.f}, contrast{1.f};

    explicit BlackWhiteEffect(VulkanContext& ctx) {
        init(ctx, "shaders/fullscreen.vert.spv", "shaders/black_white.frag.spv",
             sizeof(Params), "black_white");
        addParam("intensity", &intensity);
        addParam("contrast", &contrast);
    }
    void fillParams(TimeUs t, void* out) override {
        auto* p = static_cast<Params*>(out);
        p->intensity = intensity.evaluate(t);
        p->contrast = contrast.evaluate(t);
    }
private:
    struct Params { float intensity, contrast; };
};

// "Filtros" (Fase K): efectos que solo cambian color, distintos de VFX
// (distorsión/técnicos). Mismo patrón que BlackWhiteEffect: un único
// "intensity" que mezcla color original vs. transformado.
class SepiaEffect : public GpuEffectNode {
public:
    Property<float> intensity{1.f};

    explicit SepiaEffect(VulkanContext& ctx) {
        init(ctx, "shaders/fullscreen.vert.spv", "shaders/sepia.frag.spv",
             sizeof(Params), "sepia");
        addParam("intensity", &intensity);
    }
    void fillParams(TimeUs t, void* out) override {
        auto* p = static_cast<Params*>(out);
        p->intensity = intensity.evaluate(t);
    }
private:
    struct Params { float intensity; };
};

class CinematicEffect : public GpuEffectNode {
public:
    Property<float> intensity{1.f};

    explicit CinematicEffect(VulkanContext& ctx) {
        init(ctx, "shaders/fullscreen.vert.spv", "shaders/cinematic.frag.spv",
             sizeof(Params), "cinematic");
        addParam("intensity", &intensity);
    }
    void fillParams(TimeUs t, void* out) override {
        auto* p = static_cast<Params*>(out);
        p->intensity = intensity.evaluate(t);
    }
private:
    struct Params { float intensity; };
};

class SharpenEffect : public GpuEffectNode {
public:
    Property<float> amount{0.5f};

    explicit SharpenEffect(VulkanContext& ctx) {
        init(ctx, "shaders/fullscreen.vert.spv", "shaders/sharpen.frag.spv",
             sizeof(Params), "sharpen");
        addParam("amount", &amount);
    }
    void fillParams(TimeUs t, void* out) override {
        auto* p = static_cast<Params*>(out);
        p->amount = amount.evaluate(t);
    }
private:
    struct Params { float amount; };
};

// Grano de película: intensity/size keyframeables como cualquier otro
// efecto; uTime NO es un Property (no tiene sentido animarlo a mano vía
// keyframes) — se deriva directo de TimeUs en cada fillParams() para que el
// ruido cambie frame a frame sin intervención del usuario.
class FilmGrainEffect : public GpuEffectNode {
public:
    Property<float> intensity{0.4f}, size{1.5f};

    explicit FilmGrainEffect(VulkanContext& ctx) {
        init(ctx, "shaders/fullscreen.vert.spv", "shaders/film_grain.frag.spv",
             sizeof(Params), "film_grain");
        addParam("intensity", &intensity);
        addParam("size", &size);
    }
    void fillParams(TimeUs t, void* out) override {
        auto* p = static_cast<Params*>(out);
        p->intensity = intensity.evaluate(t);
        p->size = size.evaluate(t);
        p->uTime = float(t) / 1'000'000.f;
    }
private:
    struct Params { float intensity, size, uTime; };
};

class RgbSplitEffect : public GpuEffectNode {
public:
    Property<float> amount{0.01f}, angleDeg{0.f};

    explicit RgbSplitEffect(VulkanContext& ctx) {
        init(ctx, "shaders/fullscreen.vert.spv", "shaders/rgb_split.frag.spv",
             sizeof(Params), "rgb_split");
        addParam("amount", &amount);
        addParam("angleDeg", &angleDeg);
    }
    void fillParams(TimeUs t, void* out) override {
        auto* p = static_cast<Params*>(out);
        p->amount = amount.evaluate(t);
        p->angleDeg = angleDeg.evaluate(t);
    }
private:
    struct Params { float amount, angleDeg; };
};

// Glitch/VHS animado — portado de AuraPlay (nova_core/src/engine/Shaders.hpp,
// EFFECT_GLITCH_SHADER). Mismo patrón que FilmGrainEffect: uTime NO es un
// Property keyframeable (no tiene sentido animarlo a mano), se deriva directo
// de TimeUs en cada fillParams() para que el ruido/RGB-split se mueva frame a
// frame sin intervención del usuario — el pipeline de efectos YA tiene TimeUs
// disponible en fillParams(TimeUs t, void* out), así que esto no requirió
// ningún cambio de firma/arquitectura, solo replicar lo que film_grain ya
// hacía.
class GlitchVhsEffect : public GpuEffectNode {
public:
    Property<float> intensity{0.5f}, scanlines{800.f};

    explicit GlitchVhsEffect(VulkanContext& ctx) {
        init(ctx, "shaders/fullscreen.vert.spv", "shaders/glitch_vhs.frag.spv",
             sizeof(Params), "glitch_vhs");
        addParam("intensity", &intensity);
        addParam("scanlines", &scanlines);
    }
    void fillParams(TimeUs t, void* out) override {
        auto* p = static_cast<Params*>(out);
        p->intensity = intensity.evaluate(t);
        p->scanlines = scanlines.evaluate(t);
        p->uTime = float(t) / 1'000'000.f;
    }
private:
    struct Params { float intensity, scanlines, uTime; };
};

class PixelateEffect : public GpuEffectNode {
public:
    Property<float> pixelSize{8.f};

    explicit PixelateEffect(VulkanContext& ctx) {
        init(ctx, "shaders/fullscreen.vert.spv", "shaders/pixelate.frag.spv",
             sizeof(Params), "pixelate");
        addParam("pixelSize", &pixelSize);
    }
    void fillParams(TimeUs t, void* out) override {
        auto* p = static_cast<Params*>(out);
        p->pixelSize = pixelSize.evaluate(t);
    }
private:
    struct Params { float pixelSize; };
};

// Bloom de una sola pasada (ver comentario en shaders/glow.frag): a
// diferencia de BlurEffect, NO necesita override de apply() ni scratch
// propio — el umbral+blur+composite entran en un solo draw.
class GlowEffect : public GpuEffectNode {
public:
    // Fase 3: glow profesional con bright-pass gamma-correcto y espiral Fibonacci.
    // softness: suavidad del umbral (default 0.15 — rango suave sin halos duros)
    Property<float> threshold{0.65f}, intensity{0.8f}, radius{5.f}, softness{0.15f};

    explicit GlowEffect(VulkanContext& ctx) {
        init(ctx, "shaders/fullscreen.vert.spv", "shaders/glow.frag.spv",
             sizeof(Params), "glow");
        addParam("threshold", &threshold);
        addParam("intensity", &intensity);
        addParam("radius", &radius);
        addParam("softness", &softness);
    }
    void fillParams(TimeUs t, void* out) override {
        auto* p = static_cast<Params*>(out);
        p->threshold = threshold.evaluate(t);
        p->intensity = intensity.evaluate(t);
        p->radius    = radius.evaluate(t);
        p->softness  = softness.evaluate(t);
    }
private:
    struct Params { float threshold, intensity, radius, softness; };
};


// Warp radial de UV (fisheye/pinch). Cierra el hueco detectado al analizar
// los templates .xyt de MogaPlay: era la única categoría semántica sin
// equivalente en el catálogo (ver ROADMAP.md, sección "Efectos modulares").
class UvWarpEffect : public GpuEffectNode {
public:
    Property<float> strength{0.4f}, radius{0.6f}, centerX{0.5f}, centerY{0.5f};

    explicit UvWarpEffect(VulkanContext& ctx) {
        init(ctx, "shaders/fullscreen.vert.spv", "shaders/uv_warp.frag.spv",
             sizeof(Params), "uv_warp");
        addParam("strength", &strength);
        addParam("radius", &radius);
        addParam("centerX", &centerX);
        addParam("centerY", &centerY);
    }
    void fillParams(TimeUs t, void* out) override {
        auto* p = static_cast<Params*>(out);
        p->strength = strength.evaluate(t);
        p->radius = radius.evaluate(t);
        p->centerX = centerX.evaluate(t);
        p->centerY = centerY.evaluate(t);
    }
private:
    struct Params { float strength, radius, centerX, centerY; };
};

class MirrorEffect : public GpuEffectNode {
public:
    Property<float> mode{0.f}, offset{0.5f};

    explicit MirrorEffect(VulkanContext& ctx) {
        init(ctx, "shaders/fullscreen.vert.spv", "shaders/mirror.frag.spv",
             sizeof(Params), "mirror");
        addParam("mode", &mode);
        addParam("offset", &offset);
    }
    void fillParams(TimeUs t, void* out) override {
        auto* p = static_cast<Params*>(out);
        p->mode = mode.evaluate(t);
        p->offset = offset.evaluate(t);
    }
private:
    struct Params { float mode, offset; };
};

class KaleidoscopeEffect : public GpuEffectNode {
public:
    Property<float> segments{6.f}, speed{0.5f};

    explicit KaleidoscopeEffect(VulkanContext& ctx) {
        init(ctx, "shaders/fullscreen.vert.spv", "shaders/kaleidoscope.frag.spv",
             sizeof(Params), "kaleidoscope");
        addParam("segments", &segments);
        addParam("speed", &speed);
    }
    void fillParams(TimeUs t, void* out) override {
        auto* p = static_cast<Params*>(out);
        p->segments = segments.evaluate(t);
        p->speed = speed.evaluate(t);
        p->uTime = float(t) / 1'000'000.f;
    }
private:
    struct Params { float segments, speed, uTime; };
};

class EdgeDetectEffect : public GpuEffectNode {
public:
    Property<float> intensity{1.5f}, mixBg{0.f}, r{0.3f}, g{0.9f}, b{1.f};

    explicit EdgeDetectEffect(VulkanContext& ctx) {
        init(ctx, "shaders/fullscreen.vert.spv", "shaders/edge_detect.frag.spv",
             sizeof(Params), "edge_detect");
        addParam("intensity", &intensity);
        addParam("mixBg", &mixBg);
        addParam("r", &r);
        addParam("g", &g);
        addParam("b", &b);
    }
    void fillParams(TimeUs t, void* out) override {
        auto* p = static_cast<Params*>(out);
        p->intensity = intensity.evaluate(t);
        p->mixBg = mixBg.evaluate(t);
        p->r = r.evaluate(t);
        p->g = g.evaluate(t);
        p->b = b.evaluate(t);
    }
private:
    struct Params { float intensity, mixBg, r, g, b; };
};

class WaveWarpEffect : public GpuEffectNode {
public:
    Property<float> amplitude{0.03f}, frequency{20.f}, speed{2.f};

    explicit WaveWarpEffect(VulkanContext& ctx) {
        init(ctx, "shaders/fullscreen.vert.spv", "shaders/wave_warp.frag.spv",
             sizeof(Params), "wave_warp");
        addParam("amplitude", &amplitude);
        addParam("frequency", &frequency);
        addParam("speed", &speed);
    }
    void fillParams(TimeUs t, void* out) override {
        auto* p = static_cast<Params*>(out);
        p->amplitude = amplitude.evaluate(t);
        p->frequency = frequency.evaluate(t);
        p->speed = speed.evaluate(t);
        p->uTime = float(t) / 1'000'000.f;
    }
private:
    struct Params { float amplitude, frequency, speed, uTime; };
};

class CrtTvEffect : public GpuEffectNode {
public:
    Property<float> curvature{0.08f}, scanlines{0.6f}, vignette{0.5f};

    explicit CrtTvEffect(VulkanContext& ctx) {
        init(ctx, "shaders/fullscreen.vert.spv", "shaders/crt_tv.frag.spv",
             sizeof(Params), "crt_tv");
        addParam("curvature", &curvature);
        addParam("scanlines", &scanlines);
        addParam("vignette", &vignette);
    }
    void fillParams(TimeUs t, void* out) override {
        auto* p = static_cast<Params*>(out);
        p->curvature = curvature.evaluate(t);
        p->scanlines = scanlines.evaluate(t);
        p->vignette = vignette.evaluate(t);
        p->uTime = float(t) / 1'000'000.f;
    }
private:
    struct Params { float curvature, scanlines, vignette, uTime; };
};

class ColorInvertEffect : public GpuEffectNode {
public:
    Property<float> intensity{1.f}, solarize{0.f};

    explicit ColorInvertEffect(VulkanContext& ctx) {
        init(ctx, "shaders/fullscreen.vert.spv", "shaders/color_invert.frag.spv",
             sizeof(Params), "color_invert");
        addParam("intensity", &intensity);
        addParam("solarize", &solarize);
    }
    void fillParams(TimeUs t, void* out) override {
        auto* p = static_cast<Params*>(out);
        p->intensity = intensity.evaluate(t);
        p->solarize = solarize.evaluate(t);
    }
private:
    struct Params { float intensity, solarize; };
};

class DreamBlurEffect : public GpuEffectNode {
public:
    Property<float> intensity{0.6f}, glow{0.7f};

    explicit DreamBlurEffect(VulkanContext& ctx) {
        init(ctx, "shaders/fullscreen.vert.spv", "shaders/dream_blur.frag.spv",
             sizeof(Params), "dream_blur");
        addParam("intensity", &intensity);
        addParam("glow", &glow);
    }
    void fillParams(TimeUs t, void* out) override {
        auto* p = static_cast<Params*>(out);
        p->intensity = intensity.evaluate(t);
        p->glow = glow.evaluate(t);
    }
private:
    struct Params { float intensity, glow; };
};

class NeonOutlineEffect : public GpuEffectNode {
public:
    Property<float> thickness{1.5f}, r{0.3f}, g{0.9f}, b{1.f};

    explicit NeonOutlineEffect(VulkanContext& ctx) {
        init(ctx, "shaders/fullscreen.vert.spv", "shaders/neon_outline.frag.spv",
             sizeof(Params), "neon_outline");
        addParam("thickness", &thickness);
        addParam("r", &r);
        addParam("g", &g);
        addParam("b", &b);
    }
    void fillParams(TimeUs t, void* out) override {
        auto* p = static_cast<Params*>(out);
        p->thickness = thickness.evaluate(t);
        p->r = r.evaluate(t);
        p->g = g.evaluate(t);
        p->b = b.evaluate(t);
    }
private:
    struct Params { float thickness, r, g, b; };
};

class DuoToneEffect : public GpuEffectNode {
public:
    Property<float> r1{0.08f}, g1{0.05f}, b1{0.3f};
    Property<float> r2{1.0f}, g2{0.8f}, b2{0.2f};

    explicit DuoToneEffect(VulkanContext& ctx) {
        init(ctx, "shaders/fullscreen.vert.spv", "shaders/duo_tone.frag.spv",
             sizeof(Params), "duo_tone");
        addParam("r1", &r1); addParam("g1", &g1); addParam("b1", &b1);
        addParam("r2", &r2); addParam("g2", &g2); addParam("b2", &b2);
    }
    void fillParams(TimeUs t, void* out) override {
        auto* p = static_cast<Params*>(out);
        p->r1 = r1.evaluate(t); p->g1 = g1.evaluate(t); p->b1 = b1.evaluate(t);
        p->r2 = r2.evaluate(t); p->g2 = g2.evaluate(t); p->b2 = b2.evaluate(t);
    }
private:
    struct Params { float r1, g1, b1, r2, g2, b2; };
};

class ChromaticShiftEffect : public GpuEffectNode {
public:
    Property<float> amount{0.02f}, angle{0.785f};

    explicit ChromaticShiftEffect(VulkanContext& ctx) {
        init(ctx, "shaders/fullscreen.vert.spv", "shaders/chromatic_shift.frag.spv",
             sizeof(Params), "chromatic_shift");
        addParam("amount", &amount);
        addParam("angle", &angle);
    }
    void fillParams(TimeUs t, void* out) override {
        auto* p = static_cast<Params*>(out);
        p->amount = amount.evaluate(t);
        p->angle = angle.evaluate(t);
    }
private:
    struct Params { float amount, angle; };
};

class OldFilmEffect : public GpuEffectNode {
public:
    Property<float> intensity{0.8f}, scratches{0.5f};

    explicit OldFilmEffect(VulkanContext& ctx) {
        init(ctx, "shaders/fullscreen.vert.spv", "shaders/old_film.frag.spv",
             sizeof(Params), "old_film");
        addParam("intensity", &intensity);
        addParam("scratches", &scratches);
    }
    void fillParams(TimeUs t, void* out) override {
        auto* p = static_cast<Params*>(out);
        p->intensity = intensity.evaluate(t);
        p->scratches = scratches.evaluate(t);
        p->uTime = float(t) / 1'000'000.f;
    }
private:
    struct Params { float intensity, scratches, uTime; };
};

class RippleEffect : public GpuEffectNode {
public:
    Property<float> amplitude{0.03f}, frequency{20.f}, speed{2.f};

    explicit RippleEffect(VulkanContext& ctx) {
        init(ctx, "shaders/fullscreen.vert.spv", "shaders/ripple.frag.spv",
             sizeof(Params), "ripple");
        addParam("amplitude", &amplitude);
        addParam("frequency", &frequency);
        addParam("speed", &speed);
    }
    void fillParams(TimeUs t, void* out) override {
        auto* p = static_cast<Params*>(out);
        p->amplitude = amplitude.evaluate(t);
        p->frequency = frequency.evaluate(t);
        p->speed = speed.evaluate(t);
        p->uTime = float(t) / 1'000'000.f;
    }
private:
    struct Params { float amplitude, frequency, speed, uTime; };
};

// ── Stylize / Distort (nuevos) ────────────────────────────────────────────

class TwirlEffect : public GpuEffectNode {
public:
    Property<float> strength{180.f}, radius{0.5f}, centerX{0.5f}, centerY{0.5f};

    explicit TwirlEffect(VulkanContext& ctx) {
        init(ctx, "shaders/fullscreen.vert.spv", "shaders/twirl.frag.spv",
             sizeof(Params), "twirl");
        addParam("strength", &strength);
        addParam("radius", &radius);
        addParam("centerX", &centerX);
        addParam("centerY", &centerY);
    }
    void fillParams(TimeUs t, void* out) override {
        auto* p = static_cast<Params*>(out);
        p->strength = strength.evaluate(t);
        p->radius   = radius.evaluate(t);
        p->centerX  = centerX.evaluate(t);
        p->centerY  = centerY.evaluate(t);
    }
private:
    struct Params { float strength, radius, centerX, centerY; };
};

class BulgeEffect : public GpuEffectNode {
public:
    Property<float> amount{1.f}, radius{0.4f}, centerX{0.5f}, centerY{0.5f};

    explicit BulgeEffect(VulkanContext& ctx) {
        init(ctx, "shaders/fullscreen.vert.spv", "shaders/bulge.frag.spv",
             sizeof(Params), "bulge");
        addParam("amount", &amount);
        addParam("radius", &radius);
        addParam("centerX", &centerX);
        addParam("centerY", &centerY);
    }
    void fillParams(TimeUs t, void* out) override {
        auto* p = static_cast<Params*>(out);
        p->amount   = amount.evaluate(t);
        p->radius   = radius.evaluate(t);
        p->centerX  = centerX.evaluate(t);
        p->centerY  = centerY.evaluate(t);
    }
private:
    struct Params { float amount, radius, centerX, centerY; };
};

class RoughenEffect : public GpuEffectNode {
public:
    Property<float> scale{60.f}, amplitude{0.02f}, octaves{4.f};

    explicit RoughenEffect(VulkanContext& ctx) {
        init(ctx, "shaders/fullscreen.vert.spv", "shaders/roughen.frag.spv",
             sizeof(Params), "roughen");
        addParam("scale", &scale);
        addParam("amplitude", &amplitude);
        addParam("octaves", &octaves);
    }
    void fillParams(TimeUs t, void* out) override {
        auto* p = static_cast<Params*>(out);
        p->scale      = scale.evaluate(t);
        p->amplitude  = amplitude.evaluate(t);
        p->octaves    = octaves.evaluate(t);
    }
private:
    struct Params { float scale, amplitude, octaves; };
};

class ChannelMixerEffect : public GpuEffectNode {
public:
    // Filas por defecto = identidad.
    Property<float> rMixR{1.f}, rMixG{0.f}, rMixB{0.f};
    Property<float> gMixR{0.f}, gMixG{1.f}, gMixB{0.f};
    Property<float> bMixR{0.f}, bMixG{0.f}, bMixB{1.f};

    explicit ChannelMixerEffect(VulkanContext& ctx) {
        init(ctx, "shaders/fullscreen.vert.spv", "shaders/channel_mixer.frag.spv",
             sizeof(Params), "channel_mixer");
        addParam("rMixR", &rMixR);   addParam("rMixG", &rMixG);   addParam("rMixB", &rMixB);
        addParam("gMixR", &gMixR);   addParam("gMixG", &gMixG);   addParam("gMixB", &gMixB);
        addParam("bMixR", &bMixR);   addParam("bMixG", &bMixG);   addParam("bMixB", &bMixB);
    }
    void fillParams(TimeUs t, void* out) override {
        auto* p = static_cast<Params*>(out);
        p->rMixR = rMixR.evaluate(t);     p->rMixG = rMixG.evaluate(t);     p->rMixB = rMixB.evaluate(t);
        p->gMixR = gMixR.evaluate(t);     p->gMixG = gMixG.evaluate(t);     p->gMixB = gMixB.evaluate(t);
        p->bMixR = bMixR.evaluate(t);     p->bMixG = bMixG.evaluate(t);     p->bMixB = bMixB.evaluate(t);
    }
private:
    struct Params { float rMixR, rMixG, rMixB, gMixR, gMixG, gMixB, bMixR, bMixG, bMixB; };
};

class MeshWarpEffect : public GpuEffectNode {
public:
    Property<float> amplitude{0.06f}, frequency{6.f}, speed{1.f};

    explicit MeshWarpEffect(VulkanContext& ctx) {
        init(ctx, "shaders/fullscreen.vert.spv", "shaders/mesh_warp.frag.spv",
             sizeof(Params), "mesh_warp");
        addParam("amplitude", &amplitude);
        addParam("frequency", &frequency);
        addParam("speed", &speed);
    }
    void fillParams(TimeUs t, void* out) override {
        auto* p = static_cast<Params*>(out);
        p->amplitude = amplitude.evaluate(t);
        p->frequency = frequency.evaluate(t);
        p->speed = speed.evaluate(t);
        p->uTime = float(t) / 1'000'000.f;
    }
private:
    struct Params { float amplitude, frequency, speed, uTime; };
};

// Desplazamiento turbulento: el mismo ruido del roughen, pero con el
// desplazamiento grande y lento (deforma la imagen en vez de asperearla).
class TurbulentDisplaceEffect : public GpuEffectNode {
public:
    Property<float> scale{18.f}, amplitude{0.12f}, octaves{3.f};

    explicit TurbulentDisplaceEffect(VulkanContext& ctx) {
        init(ctx, "shaders/fullscreen.vert.spv", "shaders/roughen.frag.spv",
             sizeof(Params), "turbulent_displace");
        addParam("scale", &scale);
        addParam("amplitude", &amplitude);
        addParam("octaves", &octaves);
    }
    void fillParams(TimeUs t, void* out) override {
        auto* p = static_cast<Params*>(out);
        p->scale      = scale.evaluate(t);
        p->amplitude  = amplitude.evaluate(t);
        p->octaves    = octaves.evaluate(t);
    }
private:
    struct Params { float scale, amplitude, octaves; };
};

class ChannelShuffleEffect : public GpuEffectNode {
public:
    Property<float> order{0.f};

    explicit ChannelShuffleEffect(VulkanContext& ctx) {
        init(ctx, "shaders/fullscreen.vert.spv", "shaders/channel_shuffle.frag.spv",
             sizeof(Params), "channel_shuffle");
        addParam("order", &order);
    }
    void fillParams(TimeUs t, void* out) override {
        auto* p = static_cast<Params*>(out);
        p->order = order.evaluate(t);
    }
private:
    struct Params { float order; };
};

// ── Timewarp (efectos de tiempo) ────────────────────────────────────────────
//
// El efecto de tiempo de After Effects: re-muestrea la capa entre DOS
// fotogramas para que un cambio de velocidad no dé tirones.
//
// A diferencia de los demás efectos, este necesita una segunda textura: el
// fotograma VECINO del que se está dibujando (el siguiente en la fuente). El
// dibujante lo pide al decodificador (ver FrameRenderer::render) y se lo pasa
// con setAuxView().
//
// La fracción (dónde cae el instante pedido entre los dos fotogramas) NO es un
// parámetro: la calcula el dibujante, que es quien sabe la cadencia de la
// fuente y el instante pedido. Va en el FrameContext.
class TimeWarpEffect : public GpuEffectNode {
public:
    // 0 = fotogramas enteros · 1 = mezcla · 2 = movimiento de píxeles
    Property<float> method{1.f};
    Property<float> radius{3.f};       // radio de búsqueda del movimiento (px)
    Property<float> blockSize{8.f};    // lado del bloque (px)

    explicit TimeWarpEffect(VulkanContext& ctx) {
        init(ctx, "shaders/fullscreen.vert.spv", "shaders/time_warp.frag.spv",
             sizeof(Params), "time_warp", /*extraCombinedSamplers=*/1);
        addParam("method", &method);
        addParam("radius", &radius);
        addParam("blockSize", &blockSize);
    }

    void fillParams(TimeUs t, void* out) override { fillParams(t, out, FrameContext{}); }
    void fillParams(TimeUs t, void* out, const FrameContext& ctx) {
        auto* p = static_cast<Params*>(out);
        p->method     = method.evaluate(t);
        p->fraction   = ctx.fraction;
        p->radius     = radius.evaluate(t);
        p->blockSize  = blockSize.evaluate(t);
        p->size[0]    = float(ctx.width);
        p->size[1]    = float(ctx.height);
    }

    // Sí: este efecto necesita el fotograma siguiente de la fuente.
    bool needsNeighbourFrame() const override { return true; }

    void apply(VkCommandBuffer cmd, GpuImage& in, GpuImage& out,
               DescriptorPool& pool, TimeUs t) override {
        FrameContext empty;
        applyWithContext(cmd, in, out, pool, t, empty);
    }

    void applyWithContext(VkCommandBuffer cmd, GpuImage& in, GpuImage& out,
                          DescriptorPool& pool, TimeUs t, const FrameContext& ctx) override {
        // Sin fotograma vecino no hay nada que mezclar: se copia tal cual.
        if (!isValid() || !ctx.auxView) { fallbackCopy(cmd, in, out); return; }

        VkDescriptorSet set = pool.alloc(prog_->dsl);
        if (set == VK_NULL_HANDLE) { fallbackCopy(cmd, in, out); return; }
        VkDescriptorImageInfo infos[2] = {
            {prog_->sampler, in.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
            {prog_->sampler, ctx.auxView, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
        };
        VkWriteDescriptorSet writes[2]{};
        for (int i = 0; i < 2; i++) {
            writes[i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
            writes[i].dstSet = set;
            writes[i].dstBinding = uint32_t(i);
            writes[i].descriptorCount = 1;
            writes[i].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
            writes[i].pImageInfo = &infos[i];
        }
        vkUpdateDescriptorSets(ctx_->device(), 2, writes, 0, nullptr);

        uint8_t pushBlock[kMaxPush] = {};
        fillParams(t, pushBlock, ctx);

        in.transition(cmd, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        out.transition(cmd, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);

        VkRenderingAttachmentInfo att{};
        att.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
        att.imageView = out.view;
        att.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        att.loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        att.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        VkRenderingInfo ri{};
        ri.sType = VK_STRUCTURE_TYPE_RENDERING_INFO;
        ri.renderArea = {{0, 0}, {out.width, out.height}};
        ri.layerCount = 1; ri.colorAttachmentCount = 1; ri.pColorAttachments = &att;

        vkCmdBeginRendering(cmd, &ri);
        VkViewport vp{0, 0, float(out.width), float(out.height), 0.f, 1.f};
        vkCmdSetViewport(cmd, 0, 1, &vp);
        VkRect2D sc{{0, 0}, {out.width, out.height}};
        vkCmdSetScissor(cmd, 0, 1, &sc);
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, prog_->pipeline);
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, prog_->layout,
                                0, 1, &set, 0, nullptr);
        if (prog_->pushSize > 0)
            vkCmdPushConstants(cmd, prog_->layout, VK_SHADER_STAGE_FRAGMENT_BIT, 0,
                               uint32_t(prog_->pushSize), pushBlock);
        vkCmdDraw(cmd, 3, 1, 0, 0);
        vkCmdEndRendering(cmd);
    }

private:
    struct Params {
        float method;
        float fraction;
        float radius;
        float blockSize;
        float size[2];
    };
};

// ── Echo (After Effects Time › Echo) ────────────────────────────────────────
class EchoEffect : public GpuEffectNode {
public:
    Property<float> echoes{3.f};
    Property<float> decay{0.65f};
    Property<float> startingIntensity{1.0f};
    Property<float> operatorMode{0.f}; // 0 Add · 1 Max · 2 Min · 3 Screen · 4 Back · 5 Front · 6 Blend
    Property<float> offsetX{0.018f};
    Property<float> offsetY{0.008f};

    explicit EchoEffect(VulkanContext& ctx) {
        init(ctx, "shaders/fullscreen.vert.spv", "shaders/echo.frag.spv",
             sizeof(Params), "echo", /*extraCombinedSamplers=*/1);
        addParam("echoes", &echoes);
        addParam("decay", &decay);
        addParam("startingIntensity", &startingIntensity);
        addParam("operatorMode", &operatorMode);
        addParam("offsetX", &offsetX);
        addParam("offsetY", &offsetY);
    }

    void fillParams(TimeUs t, void* out) override {
        auto* p = static_cast<Params*>(out);
        p->echoes            = echoes.evaluate(t);
        p->decay             = decay.evaluate(t);
        p->startingIntensity = startingIntensity.evaluate(t);
        p->operatorMode      = operatorMode.evaluate(t);
        p->offsetX           = offsetX.evaluate(t);
        p->offsetY           = offsetY.evaluate(t);
    }

    bool needsNeighbourFrame() const override { return true; }

    void apply(VkCommandBuffer cmd, GpuImage& in, GpuImage& out,
               DescriptorPool& pool, TimeUs t) override {
        FrameContext empty;
        applyWithContext(cmd, in, out, pool, t, empty);
    }

    void applyWithContext(VkCommandBuffer cmd, GpuImage& in, GpuImage& out,
                          DescriptorPool& pool, TimeUs t, const FrameContext& ctx) override {
        if (!isValid()) { fallbackCopy(cmd, in, out); return; }
        VkDescriptorSet set = pool.alloc(prog_->dsl);
        if (set == VK_NULL_HANDLE) { fallbackCopy(cmd, in, out); return; }
        VkImageView aux = ctx.auxView != VK_NULL_HANDLE ? ctx.auxView : in.view;
        VkDescriptorImageInfo infos[2] = {
            {prog_->sampler, in.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
            {prog_->sampler, aux,     VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
        };
        VkWriteDescriptorSet writes[2]{};
        for (int i = 0; i < 2; i++) {
            writes[i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
            writes[i].dstSet = set;
            writes[i].dstBinding = uint32_t(i);
            writes[i].descriptorCount = 1;
            writes[i].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
            writes[i].pImageInfo = &infos[i];
        }
        vkUpdateDescriptorSets(ctx_->device(), 2, writes, 0, nullptr);

        uint8_t pushBlock[kMaxPush] = {};
        fillParams(t, pushBlock);

        in.transition(cmd, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        out.transition(cmd, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);

        VkRenderingAttachmentInfo att{};
        att.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
        att.imageView = out.view;
        att.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        att.loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        att.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        VkRenderingInfo ri{};
        ri.sType = VK_STRUCTURE_TYPE_RENDERING_INFO;
        ri.renderArea = {{0, 0}, {out.width, out.height}};
        ri.layerCount = 1; ri.colorAttachmentCount = 1; ri.pColorAttachments = &att;

        vkCmdBeginRendering(cmd, &ri);
        VkViewport vp{0, 0, float(out.width), float(out.height), 0.f, 1.f};
        vkCmdSetViewport(cmd, 0, 1, &vp);
        VkRect2D sc{{0, 0}, {out.width, out.height}};
        vkCmdSetScissor(cmd, 0, 1, &sc);
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, prog_->pipeline);
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, prog_->layout,
                                0, 1, &set, 0, nullptr);
        vkCmdPushConstants(cmd, prog_->layout, VK_SHADER_STAGE_FRAGMENT_BIT, 0,
                           uint32_t(prog_->pushSize), pushBlock);
        vkCmdDraw(cmd, 3, 1, 0, 0);
        vkCmdEndRendering(cmd);
    }

private:
    struct Params {
        float echoes, decay, startingIntensity, operatorMode, offsetX, offsetY;
    };
};

// ── Time Difference (After Effects Time › Time Difference) ──────────────────
class TimeDifferenceEffect : public GpuEffectNode {
public:
    Property<float> contrast{2.5f};
    Property<float> absolute{1.f};
    Property<float> mixOriginal{0.25f};

    explicit TimeDifferenceEffect(VulkanContext& ctx) {
        init(ctx, "shaders/fullscreen.vert.spv", "shaders/time_difference.frag.spv",
             sizeof(Params), "time_difference", /*extraCombinedSamplers=*/1);
        addParam("contrast", &contrast);
        addParam("absolute", &absolute);
        addParam("mixOriginal", &mixOriginal);
    }

    void fillParams(TimeUs t, void* out) override { fillParams(t, out, false); }
    void fillParams(TimeUs t, void* out, bool hasAux) {
        auto* p = static_cast<Params*>(out);
        p->contrast    = contrast.evaluate(t);
        p->absolute    = absolute.evaluate(t);
        p->mixOriginal = mixOriginal.evaluate(t);
        p->hasAux      = hasAux ? 1.f : 0.f;
    }

    bool needsNeighbourFrame() const override { return true; }

    void apply(VkCommandBuffer cmd, GpuImage& in, GpuImage& out,
               DescriptorPool& pool, TimeUs t) override {
        FrameContext empty;
        applyWithContext(cmd, in, out, pool, t, empty);
    }

    void applyWithContext(VkCommandBuffer cmd, GpuImage& in, GpuImage& out,
                          DescriptorPool& pool, TimeUs t, const FrameContext& ctx) override {
        if (!isValid()) { fallbackCopy(cmd, in, out); return; }
        VkDescriptorSet set = pool.alloc(prog_->dsl);
        if (set == VK_NULL_HANDLE) { fallbackCopy(cmd, in, out); return; }
        const bool hasAux = (ctx.auxView != VK_NULL_HANDLE);
        VkImageView aux = hasAux ? ctx.auxView : in.view;
        VkDescriptorImageInfo infos[2] = {
            {prog_->sampler, in.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
            {prog_->sampler, aux,     VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
        };
        VkWriteDescriptorSet writes[2]{};
        for (int i = 0; i < 2; i++) {
            writes[i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
            writes[i].dstSet = set;
            writes[i].dstBinding = uint32_t(i);
            writes[i].descriptorCount = 1;
            writes[i].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
            writes[i].pImageInfo = &infos[i];
        }
        vkUpdateDescriptorSets(ctx_->device(), 2, writes, 0, nullptr);

        uint8_t pushBlock[kMaxPush] = {};
        fillParams(t, pushBlock, hasAux);

        in.transition(cmd, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        out.transition(cmd, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);

        VkRenderingAttachmentInfo att{};
        att.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
        att.imageView = out.view;
        att.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        att.loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        att.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        VkRenderingInfo ri{};
        ri.sType = VK_STRUCTURE_TYPE_RENDERING_INFO;
        ri.renderArea = {{0, 0}, {out.width, out.height}};
        ri.layerCount = 1; ri.colorAttachmentCount = 1; ri.pColorAttachments = &att;

        vkCmdBeginRendering(cmd, &ri);
        VkViewport vp{0, 0, float(out.width), float(out.height), 0.f, 1.f};
        vkCmdSetViewport(cmd, 0, 1, &vp);
        VkRect2D sc{{0, 0}, {out.width, out.height}};
        vkCmdSetScissor(cmd, 0, 1, &sc);
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, prog_->pipeline);
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, prog_->layout,
                                0, 1, &set, 0, nullptr);
        vkCmdPushConstants(cmd, prog_->layout, VK_SHADER_STAGE_FRAGMENT_BIT, 0,
                           uint32_t(prog_->pushSize), pushBlock);
        vkCmdDraw(cmd, 3, 1, 0, 0);
        vkCmdEndRendering(cmd);
    }

private:
    struct Params {
        float contrast, absolute, mixOriginal, hasAux;
    };
};

// ── Channel Grain (After Effects Noise & Grain › Add Grain) ─────────────────
class ChannelGrainEffect : public GpuEffectNode {
public:
    Property<float> amountR{0.35f}, amountG{0.25f}, amountB{0.45f};
    Property<float> size{1.5f};
    Property<float> saturation{0.7f};
    Property<float> shadowWeight{0.8f};
    Property<float> highlightWeight{0.2f};

    explicit ChannelGrainEffect(VulkanContext& ctx) {
        init(ctx, "shaders/fullscreen.vert.spv", "shaders/channel_grain.frag.spv",
             sizeof(Params), "channel_grain");
        addParam("amountR", &amountR);
        addParam("amountG", &amountG);
        addParam("amountB", &amountB);
        addParam("size", &size);
        addParam("saturation", &saturation);
        addParam("shadowWeight", &shadowWeight);
        addParam("highlightWeight", &highlightWeight);
    }
    void fillParams(TimeUs t, void* out) override {
        auto* p = static_cast<Params*>(out);
        p->amountR         = amountR.evaluate(t);
        p->amountG         = amountG.evaluate(t);
        p->amountB         = amountB.evaluate(t);
        p->size            = size.evaluate(t);
        p->saturation      = saturation.evaluate(t);
        p->shadowWeight    = shadowWeight.evaluate(t);
        p->highlightWeight = highlightWeight.evaluate(t);
        p->uTime           = float(t) / 1'000'000.f;
    }
private:
    struct Params {
        float amountR, amountG, amountB, size, saturation, shadowWeight, highlightWeight, uTime;
    };
};

// ── Motion Tile (porte de EffectCraft stylize2.rs :: motion_tile) ───────────
class MotionTileEffect : public GpuEffectNode {
public:
    Property<float> tileCenterX{0.5f}, tileCenterY{0.5f};
    Property<float> tileWidth{50.f}, tileHeight{50.f};
    Property<float> mirrorEdges{1.f}, phase{45.f}, horizontalPhase{1.f};

    explicit MotionTileEffect(VulkanContext& ctx) {
        init(ctx, "shaders/fullscreen.vert.spv", "shaders/motion_tile.frag.spv",
             sizeof(Params), "motion_tile");
        addParam("tileCenterX", &tileCenterX);
        addParam("tileCenterY", &tileCenterY);
        addParam("tileWidth", &tileWidth);
        addParam("tileHeight", &tileHeight);
        addParam("mirrorEdges", &mirrorEdges);
        addParam("phase", &phase);
        addParam("horizontalPhase", &horizontalPhase);
    }
    void fillParams(TimeUs t, void* out) override {
        auto* p = static_cast<Params*>(out);
        p->tileCenterX     = tileCenterX.evaluate(t);
        p->tileCenterY     = tileCenterY.evaluate(t);
        p->tileWidth       = tileWidth.evaluate(t);
        p->tileHeight      = tileHeight.evaluate(t);
        p->mirrorEdges     = mirrorEdges.evaluate(t);
        p->phase           = phase.evaluate(t);
        p->horizontalPhase = horizontalPhase.evaluate(t);
    }
private:
    struct Params {
        float tileCenterX, tileCenterY, tileWidth, tileHeight, mirrorEdges, phase, horizontalPhase;
    };
};

// ── Brush Strokes (porte de EffectCraft stylize2.rs :: brush_strokes) ───────
class BrushStrokesEffect : public GpuEffectNode {
public:
    Property<float> strokeAngle{45.f}, brushSize{3.f}, strokeLength{12.f};
    Property<float> strokeDensity{0.85f}, strokeRandomness{0.6f};
    Property<float> animateFps{8.f}, blendOriginal{0.15f};

    explicit BrushStrokesEffect(VulkanContext& ctx) {
        init(ctx, "shaders/fullscreen.vert.spv", "shaders/brush_strokes.frag.spv",
             sizeof(Params), "brush_strokes");
        addParam("strokeAngle", &strokeAngle);
        addParam("brushSize", &brushSize);
        addParam("strokeLength", &strokeLength);
        addParam("strokeDensity", &strokeDensity);
        addParam("strokeRandomness", &strokeRandomness);
        addParam("animateFps", &animateFps);
        addParam("blendOriginal", &blendOriginal);
    }
    void fillParams(TimeUs t, void* out) override {
        auto* p = static_cast<Params*>(out);
        p->strokeAngle      = strokeAngle.evaluate(t);
        p->brushSize        = brushSize.evaluate(t);
        p->strokeLength     = strokeLength.evaluate(t);
        p->strokeDensity    = strokeDensity.evaluate(t);
        p->strokeRandomness = strokeRandomness.evaluate(t);
        p->animateFps       = animateFps.evaluate(t);
        p->blendOriginal    = blendOriginal.evaluate(t);
        p->timeSec          = float(t) / 1'000'000.f;
    }
private:
    struct Params {
        float strokeAngle, brushSize, strokeLength, strokeDensity;
        float strokeRandomness, animateFps, blendOriginal, timeSec;
    };
};

// ── Animator / Motion Pack (portes de EffectCraft, licencia MIT) ────────────
// Seis efectos esenciales estilo After Effects para gráficos en movimiento,
// rótulos, revelados y deformación animable.

// 1) Light Sweep (EffectCraft generate2.rs :: light_sweep / CC Light Sweep)
class LightSweepEffect : public GpuEffectNode {
public:
    Property<float> centerX{0.5f}, centerY{0.5f}, angleDeg{-30.f}, width{0.15f};
    Property<float> intensity{1.f}, edgeIntensity{0.8f}, edgeThickness{0.02f};
    Property<float> colorR{1.f}, colorG{0.97f}, colorB{0.9f};

    explicit LightSweepEffect(VulkanContext& ctx) {
        init(ctx, "shaders/fullscreen.vert.spv", "shaders/light_sweep.frag.spv",
             sizeof(Params), "light_sweep");
        addParam("centerX", &centerX);
        addParam("centerY", &centerY);
        addParam("angleDeg", &angleDeg);
        addParam("width", &width);
        addParam("intensity", &intensity);
        addParam("edgeIntensity", &edgeIntensity);
        addParam("edgeThickness", &edgeThickness);
        addParam("colorR", &colorR);
        addParam("colorG", &colorG);
        addParam("colorB", &colorB);
    }
    void fillParams(TimeUs t, void* out) override {
        auto* p = static_cast<Params*>(out);
        p->centerX       = centerX.evaluate(t);
        p->centerY       = centerY.evaluate(t);
        p->angleDeg      = angleDeg.evaluate(t);
        p->width         = width.evaluate(t);
        p->intensity     = intensity.evaluate(t);
        p->edgeIntensity = edgeIntensity.evaluate(t);
        p->edgeThickness = edgeThickness.evaluate(t);
        p->colorR        = colorR.evaluate(t);
        p->colorG        = colorG.evaluate(t);
        p->colorB        = colorB.evaluate(t);
    }
private:
    struct Params {
        float centerX, centerY, angleDeg, width, intensity;
        float edgeIntensity, edgeThickness, colorR, colorG, colorB;
    };
};

// 2) Directional Blur (EffectCraft blur :: directional_blur)
class DirectionalBlurEffect : public GpuEffectNode {
public:
    Property<float> angleDeg{0.f}, length{0.03f}, samples{16.f};

    explicit DirectionalBlurEffect(VulkanContext& ctx) {
        init(ctx, "shaders/fullscreen.vert.spv", "shaders/directional_blur.frag.spv",
             sizeof(Params), "directional_blur");
        addParam("angleDeg", &angleDeg);
        addParam("length", &length);
        addParam("samples", &samples);
    }
    void fillParams(TimeUs t, void* out) override {
        auto* p = static_cast<Params*>(out);
        p->angleDeg   = angleDeg.evaluate(t);
        p->blurLength = length.evaluate(t);
        p->samples    = samples.evaluate(t);
    }
private:
    struct Params { float angleDeg, blurLength, samples; };
};

// 3) Drop Shadow (EffectCraft perspective.rs :: drop_shadow)
class DropShadowEffect : public GpuEffectNode {
public:
    Property<float> opacity{0.65f}, angleDeg{135.f}, distance{0.025f}, softness{0.015f};
    Property<float> shadowOnly{0.f}, colorR{0.f}, colorG{0.f}, colorB{0.f};

    explicit DropShadowEffect(VulkanContext& ctx) {
        init(ctx, "shaders/fullscreen.vert.spv", "shaders/drop_shadow.frag.spv",
             sizeof(Params), "drop_shadow");
        addParam("opacity", &opacity);
        addParam("angleDeg", &angleDeg);
        addParam("distance", &distance);
        addParam("softness", &softness);
        addParam("shadowOnly", &shadowOnly);
        addParam("colorR", &colorR);
        addParam("colorG", &colorG);
        addParam("colorB", &colorB);
    }
    void fillParams(TimeUs t, void* out) override {
        auto* p = static_cast<Params*>(out);
        p->opacity    = opacity.evaluate(t);
        p->angleDeg   = angleDeg.evaluate(t);
        p->distance   = distance.evaluate(t);
        p->softness   = softness.evaluate(t);
        p->shadowOnly = shadowOnly.evaluate(t);
        p->colorR     = colorR.evaluate(t);
        p->colorG     = colorG.evaluate(t);
        p->colorB     = colorB.evaluate(t);
    }
private:
    struct Params {
        float opacity, angleDeg, distance, softness;
        float shadowOnly, colorR, colorG, colorB;
    };
};

// 4) Linear Wipe (EffectCraft transition :: linear_wipe)
class LinearWipeEffect : public GpuEffectNode {
public:
    Property<float> completion{0.35f}, angleDeg{90.f}, feather{0.05f};

    explicit LinearWipeEffect(VulkanContext& ctx) {
        init(ctx, "shaders/fullscreen.vert.spv", "shaders/linear_wipe.frag.spv",
             sizeof(Params), "linear_wipe");
        addParam("completion", &completion);
        addParam("angleDeg", &angleDeg);
        addParam("feather", &feather);
    }
    void fillParams(TimeUs t, void* out) override {
        auto* p = static_cast<Params*>(out);
        p->completion = completion.evaluate(t);
        p->angleDeg   = angleDeg.evaluate(t);
        p->feather    = feather.evaluate(t);
    }
private:
    struct Params { float completion, angleDeg, feather; };
};

// 5) Venetian Blinds (EffectCraft transition :: venetian_blinds)
class VenetianBlindsEffect : public GpuEffectNode {
public:
    Property<float> completion{0.45f}, angleDeg{0.f}, width{0.08f}, feather{0.02f};

    explicit VenetianBlindsEffect(VulkanContext& ctx) {
        init(ctx, "shaders/fullscreen.vert.spv", "shaders/venetian_blinds.frag.spv",
             sizeof(Params), "venetian_blinds");
        addParam("completion", &completion);
        addParam("angleDeg", &angleDeg);
        addParam("width", &width);
        addParam("feather", &feather);
    }
    void fillParams(TimeUs t, void* out) override {
        auto* p = static_cast<Params*>(out);
        p->completion = completion.evaluate(t);
        p->angleDeg   = angleDeg.evaluate(t);
        p->width      = width.evaluate(t);
        p->feather    = feather.evaluate(t);
    }
private:
    struct Params { float completion, angleDeg, width, feather; };
};

// 6) Bend It (EffectCraft distort2.rs :: bend_it / CC Bend It)
class BendItEffect : public GpuEffectNode {
public:
    Property<float> bend{35.f}, startX{0.5f}, startY{0.85f}, endX{0.5f}, endY{0.15f};

    explicit BendItEffect(VulkanContext& ctx) {
        init(ctx, "shaders/fullscreen.vert.spv", "shaders/bend_it.frag.spv",
             sizeof(Params), "bend_it");
        addParam("bend", &bend);
        addParam("startX", &startX);
        addParam("startY", &startY);
        addParam("endX", &endX);
        addParam("endY", &endY);
    }
    void fillParams(TimeUs t, void* out) override {
        auto* p = static_cast<Params*>(out);
        p->bend   = bend.evaluate(t);
        p->startX = startX.evaluate(t);
        p->startY = startY.evaluate(t);
        p->endX   = endX.evaluate(t);
        p->endY   = endY.evaluate(t);
    }
private:
    struct Params { float bend, startX, startY, endX, endY; };
};

// ── Bloque 3: Shaders VFX insignia de AE 2027 (Vulkan GPU) ──

class LightWrapEffect : public GpuEffectNode {
public:
    Property<float> radius{0.025f}, intensity{0.85f}, softness{0.9f};
    Property<float> colorR{1.0f}, colorG{0.92f}, colorB{0.82f};

    explicit LightWrapEffect(VulkanContext& ctx) {
        init(ctx, "shaders/fullscreen.vert.spv", "shaders/light_wrap.frag.spv",
             sizeof(Params), "light_wrap");
        addParam("radius", &radius);
        addParam("intensity", &intensity);
        addParam("softness", &softness);
        addParam("colorR", &colorR);
        addParam("colorG", &colorG);
        addParam("colorB", &colorB);
    }
    void fillParams(TimeUs t, void* out) override {
        auto* p = static_cast<Params*>(out);
        p->radius    = radius.evaluate(t);
        p->intensity = intensity.evaluate(t);
        p->softness  = softness.evaluate(t);
        p->colorR    = colorR.evaluate(t);
        p->colorG    = colorG.evaluate(t);
        p->colorB    = colorB.evaluate(t);
    }
private:
    struct Params { float radius, intensity, softness, colorR, colorG, colorB; };
};

class CornerPinEffect : public GpuEffectNode {
public:
    Property<float> tlX{0.08f}, tlY{0.08f}, trX{0.92f}, trY{0.14f};
    Property<float> blX{0.04f}, blY{0.92f}, brX{0.96f}, brY{0.86f};

    explicit CornerPinEffect(VulkanContext& ctx) {
        init(ctx, "shaders/fullscreen.vert.spv", "shaders/corner_pin.frag.spv",
             sizeof(Params), "corner_pin");
        addParam("tlX", &tlX); addParam("tlY", &tlY);
        addParam("trX", &trX); addParam("trY", &trY);
        addParam("blX", &blX); addParam("blY", &blY);
        addParam("brX", &brX); addParam("brY", &brY);
    }
    void fillParams(TimeUs t, void* out) override {
        auto* p = static_cast<Params*>(out);
        p->tlX = tlX.evaluate(t); p->tlY = tlY.evaluate(t);
        p->trX = trX.evaluate(t); p->trY = trY.evaluate(t);
        p->blX = blX.evaluate(t); p->blY = blY.evaluate(t);
        p->brX = brX.evaluate(t); p->brY = brY.evaluate(t);
    }
private:
    struct Params { float tlX, tlY, trX, trY, blX, blY, brX, brY; };
};

class BevelAlphaEffect : public GpuEffectNode {
public:
    Property<float> thickness{0.008f}, angleDeg{-45.f}, intensity{0.9f}, softness{1.2f};

    explicit BevelAlphaEffect(VulkanContext& ctx) {
        init(ctx, "shaders/fullscreen.vert.spv", "shaders/bevel_alpha.frag.spv",
             sizeof(Params), "bevel_alpha");
        addParam("thickness", &thickness);
        addParam("angleDeg", &angleDeg);
        addParam("intensity", &intensity);
        addParam("softness", &softness);
    }
    void fillParams(TimeUs t, void* out) override {
        auto* p = static_cast<Params*>(out);
        p->thickness = thickness.evaluate(t);
        p->angleDeg  = angleDeg.evaluate(t);
        p->intensity = intensity.evaluate(t);
        p->softness  = softness.evaluate(t);
    }
private:
    struct Params { float thickness, angleDeg, intensity, softness; };
};

class LensFlareEffect : public GpuEffectNode {
public:
    Property<float> centerX{0.3f}, centerY{0.32f}, intensity{1.1f}, anamorphic{0.85f}, warmth{0.25f};

    explicit LensFlareEffect(VulkanContext& ctx) {
        init(ctx, "shaders/fullscreen.vert.spv", "shaders/lens_flare.frag.spv",
             sizeof(Params), "lens_flare");
        addParam("centerX", &centerX);
        addParam("centerY", &centerY);
        addParam("intensity", &intensity);
        addParam("anamorphic", &anamorphic);
        addParam("warmth", &warmth);
    }
    void fillParams(TimeUs t, void* out) override {
        auto* p = static_cast<Params*>(out);
        p->centerX    = centerX.evaluate(t);
        p->centerY    = centerY.evaluate(t);
        p->intensity  = intensity.evaluate(t);
        p->anamorphic = anamorphic.evaluate(t);
        p->warmth     = warmth.evaluate(t);
    }
private:
    struct Params { float centerX, centerY, intensity, anamorphic, warmth; };
};

class RadialBlurEffect : public GpuEffectNode {
public:
    Property<float> centerX{0.5f}, centerY{0.5f}, amount{0.35f}, spin{0.f};

    explicit RadialBlurEffect(VulkanContext& ctx) {
        init(ctx, "shaders/fullscreen.vert.spv", "shaders/radial_blur.frag.spv",
             sizeof(Params), "radial_blur");
        addParam("centerX", &centerX);
        addParam("centerY", &centerY);
        addParam("amount", &amount);
        addParam("spin", &spin);
    }
    void fillParams(TimeUs t, void* out) override {
        auto* p = static_cast<Params*>(out);
        p->centerX = centerX.evaluate(t);
        p->centerY = centerY.evaluate(t);
        p->amount  = amount.evaluate(t);
        p->spin    = spin.evaluate(t);
    }
private:
    struct Params { float centerX, centerY, amount, spin; };
};

// ── 5 Shaders adicionales de After Effects 2027 (CycoreFX / Stylize) ──

class CCGlassEffect : public GpuEffectNode {
public:
    Property<float> bumpHeight{1.4f}, softness{0.012f}, displacement{0.05f}, lightAngle{-45.f}, specular{1.1f};

    explicit CCGlassEffect(VulkanContext& ctx) {
        init(ctx, "shaders/fullscreen.vert.spv", "shaders/cc_glass.frag.spv",
             sizeof(Params), "cc_glass");
        addParam("bumpHeight", &bumpHeight);
        addParam("softness", &softness);
        addParam("displacement", &displacement);
        addParam("lightAngle", &lightAngle);
        addParam("specular", &specular);
    }
    void fillParams(TimeUs t, void* out) override {
        auto* p = static_cast<Params*>(out);
        p->bumpHeight   = bumpHeight.evaluate(t);
        p->softness     = softness.evaluate(t);
        p->displacement = displacement.evaluate(t);
        p->lightAngle   = lightAngle.evaluate(t);
        p->specular     = specular.evaluate(t);
    }
private:
    struct Params { float bumpHeight, softness, displacement, lightAngle, specular; };
};

class CCLightBurstEffect : public GpuEffectNode {
public:
    Property<float> centerX{0.5f}, centerY{0.5f}, rayLength{0.45f}, intensity{1.2f};

    explicit CCLightBurstEffect(VulkanContext& ctx) {
        init(ctx, "shaders/fullscreen.vert.spv", "shaders/cc_light_burst.frag.spv",
             sizeof(Params), "cc_light_burst");
        addParam("centerX", &centerX);
        addParam("centerY", &centerY);
        addParam("rayLength", &rayLength);
        addParam("intensity", &intensity);
    }
    void fillParams(TimeUs t, void* out) override {
        auto* p = static_cast<Params*>(out);
        p->centerX   = centerX.evaluate(t);
        p->centerY   = centerY.evaluate(t);
        p->rayLength = rayLength.evaluate(t);
        p->intensity = intensity.evaluate(t);
    }
private:
    struct Params { float centerX, centerY, rayLength, intensity; };
};

class CCTonerEffect : public GpuEffectNode {
public:
    Property<float> blend{0.75f}, warmth{0.15f}, hueShift{0.0f}, contrast{1.15f};

    explicit CCTonerEffect(VulkanContext& ctx) {
        init(ctx, "shaders/fullscreen.vert.spv", "shaders/cc_toner.frag.spv",
             sizeof(Params), "cc_toner");
        addParam("blend", &blend);
        addParam("warmth", &warmth);
        addParam("hueShift", &hueShift);
        addParam("contrast", &contrast);
    }
    void fillParams(TimeUs t, void* out) override {
        auto* p = static_cast<Params*>(out);
        p->blend    = blend.evaluate(t);
        p->warmth   = warmth.evaluate(t);
        p->hueShift = hueShift.evaluate(t);
        p->contrast = contrast.evaluate(t);
    }
private:
    struct Params { float blend, warmth, hueShift, contrast; };
};

class CCPageTurnEffect : public GpuEffectNode {
public:
    Property<float> foldProgress{0.25f}, angleDeg{32.f}, radius{0.14f}, backOpacity{0.85f};

    explicit CCPageTurnEffect(VulkanContext& ctx) {
        init(ctx, "shaders/fullscreen.vert.spv", "shaders/cc_page_turn.frag.spv",
             sizeof(Params), "cc_page_turn");
        addParam("foldProgress", &foldProgress);
        addParam("angleDeg", &angleDeg);
        addParam("radius", &radius);
        addParam("backOpacity", &backOpacity);
    }
    void fillParams(TimeUs t, void* out) override {
        auto* p = static_cast<Params*>(out);
        p->foldProgress = foldProgress.evaluate(t);
        p->angleDeg     = angleDeg.evaluate(t);
        p->radius       = radius.evaluate(t);
        p->backOpacity  = backOpacity.evaluate(t);
    }
private:
    struct Params { float foldProgress, angleDeg, radius, backOpacity; };
};

class CelToonEffect : public GpuEffectNode {
public:
    Property<float> levels{5.f}, edgeStrength{1.0f}, edgeThreshold{0.25f}, saturation{1.25f};

    explicit CelToonEffect(VulkanContext& ctx) {
        init(ctx, "shaders/fullscreen.vert.spv", "shaders/cel_toon.frag.spv",
             sizeof(Params), "cel_toon");
        addParam("levels", &levels);
        addParam("edgeStrength", &edgeStrength);
        addParam("edgeThreshold", &edgeThreshold);
        addParam("saturation", &saturation);
    }
    void fillParams(TimeUs t, void* out) override {
        auto* p = static_cast<Params*>(out);
        p->levels        = levels.evaluate(t);
        p->edgeStrength  = edgeStrength.evaluate(t);
        p->edgeThreshold = edgeThreshold.evaluate(t);
        p->saturation    = saturation.evaluate(t);
    }
private:
    struct Params { float levels, edgeStrength, edgeThreshold, saturation; };
};

// Fin de stylize/distort — continuar con el resto del catálogo existente.

class AsciiArtEffect : public GpuEffectNode {
public:
    Property<float> blockSize{12.f}, contrast{1.3f};

    explicit AsciiArtEffect(VulkanContext& ctx) {
        init(ctx, "shaders/fullscreen.vert.spv", "shaders/ascii_art.frag.spv",
             sizeof(Params), "ascii_art");
        addParam("blockSize", &blockSize);
        addParam("contrast", &contrast);
    }
    void fillParams(TimeUs t, void* out) override {
        auto* p = static_cast<Params*>(out);
        p->blockSize = blockSize.evaluate(t);
        p->contrast = contrast.evaluate(t);
    }
private:
    struct Params { float blockSize, contrast; };
};

class HeatHazeEffect : public GpuEffectNode {
public:
    Property<float> intensity{0.015f}, speed{2.f};

    explicit HeatHazeEffect(VulkanContext& ctx) {
        init(ctx, "shaders/fullscreen.vert.spv", "shaders/heat_haze.frag.spv",
             sizeof(Params), "heat_haze");
        addParam("intensity", &intensity);
        addParam("speed", &speed);
    }
    void fillParams(TimeUs t, void* out) override {
        auto* p = static_cast<Params*>(out);
        p->intensity = intensity.evaluate(t);
        p->speed = speed.evaluate(t);
        p->uTime = float(t) / 1'000'000.f;
    }
private:
    struct Params { float intensity, speed, uTime; };
};

class FilmPortraEffect : public GpuEffectNode {
public:
    Property<float> intensity{1.f};
    explicit FilmPortraEffect(VulkanContext& ctx) {
        init(ctx, "shaders/fullscreen.vert.spv", "shaders/filter_film_portra.frag.spv",
             sizeof(Params), "filter_film_portra");
        addParam("intensity", &intensity);
    }
    void fillParams(TimeUs t, void* out) override {
        auto* p = static_cast<Params*>(out);
        p->intensity = intensity.evaluate(t);
    }
private:
    struct Params { float intensity; };
};

class BleachBypassEffect : public GpuEffectNode {
public:
    Property<float> intensity{1.f};
    explicit BleachBypassEffect(VulkanContext& ctx) {
        init(ctx, "shaders/fullscreen.vert.spv", "shaders/filter_bleach_bypass.frag.spv",
             sizeof(Params), "filter_bleach_bypass");
        addParam("intensity", &intensity);
    }
    void fillParams(TimeUs t, void* out) override {
        auto* p = static_cast<Params*>(out);
        p->intensity = intensity.evaluate(t);
    }
private:
    struct Params { float intensity; };
};

class InfraredEffect : public GpuEffectNode {
public:
    Property<float> intensity{1.f};
    explicit InfraredEffect(VulkanContext& ctx) {
        init(ctx, "shaders/fullscreen.vert.spv", "shaders/filter_infrared.frag.spv",
             sizeof(Params), "filter_infrared");
        addParam("intensity", &intensity);
    }
    void fillParams(TimeUs t, void* out) override {
        auto* p = static_cast<Params*>(out);
        p->intensity = intensity.evaluate(t);
    }
private:
    struct Params { float intensity; };
};

class DayNightEffect : public GpuEffectNode {
public:
    Property<float> intensity{1.f};
    explicit DayNightEffect(VulkanContext& ctx) {
        init(ctx, "shaders/fullscreen.vert.spv", "shaders/filter_day_night.frag.spv",
             sizeof(Params), "filter_day_night");
        addParam("intensity", &intensity);
    }
    void fillParams(TimeUs t, void* out) override {
        auto* p = static_cast<Params*>(out);
        p->intensity = intensity.evaluate(t);
    }
private:
    struct Params { float intensity; };
};

class AnimeFilterEffect : public GpuEffectNode {
public:
    Property<float> intensity{1.f};
    explicit AnimeFilterEffect(VulkanContext& ctx) {
        init(ctx, "shaders/fullscreen.vert.spv", "shaders/filter_anime.frag.spv",
             sizeof(Params), "filter_anime");
        addParam("intensity", &intensity);
    }
    void fillParams(TimeUs t, void* out) override {
        auto* p = static_cast<Params*>(out);
        p->intensity = intensity.evaluate(t);
    }
private:
    struct Params { float intensity; };
};



// Curvas de tono: Master + R/G/B, spline Catmull-Rom por tramos (2..8 puntos
// de control por canal, editable estilo Photoshop desde la UI). Horneada a
// una LUT 256x1 en CPU cuando cambian los puntos (rebake_, no cada frame) —
// ver shaders/curves.frag para por qué esto y no push-constants.
//
// Deliberadamente NO sigue el patrón Property<float>/addParam del resto del
// catálogo: una curva es una lista de N puntos (x,y), no un escalar
// keyframeable por nombre — forzarla a ese molde habría sido peor que un
// camino aparte. clone() se sobreescribe para copiar los puntos crudos en
// vez de depender de params_ (que queda vacío para este efecto a propósito).

// ESCRITORIO: la LUT de un efecto (curvas de color, .cube) es un recurso de
// GPU con vida propia. El historial de deshacer clona los efectos en cada
// paso: si cada clon tuviera su propia LUT, 100 pasos serían 100 imágenes de
// 256 KB y 100 horneados innecesarios. Con un tenedor compartido por
// referencia, los clones que NO cambian la curva comparten la misma imagen
// (y no la re-hornean); el que cambia la curva crea la suya.
//
// El tenedor libera en su destructor, cuando ya no queda nadie: por eso es
// seguro compartirlo (antes, compartir el VkImage a pelo era un doble
// free: el dueño y el clon se destruyen por separado).
struct SharedLut {
    VkDevice dev = VK_NULL_HANDLE;
    VkImage image = VK_NULL_HANDLE;
    VkImageView view = VK_NULL_HANDLE;
    VkDeviceMemory mem = VK_NULL_HANDLE;

    ~SharedLut() { destroy(); }
    SharedLut() = default;
    SharedLut(const SharedLut&) = delete;
    SharedLut& operator=(const SharedLut&) = delete;

    void destroy() {
        if (!dev) return;
        if (view) { vkDestroyImageView(dev, view, nullptr); view = VK_NULL_HANDLE; }
        if (image) { vkDestroyImage(dev, image, nullptr); image = VK_NULL_HANDLE; }
        if (mem) { vkFreeMemory(dev, mem, nullptr); mem = VK_NULL_HANDLE; }
    }
};

class CurvesEffect : public GpuEffectNode {
public:
    static constexpr int kMaxPoints = 8;
    enum Channel { kMaster = 0, kRed = 1, kGreen = 2, kBlue = 3, kChannelCount = 4 };

    explicit CurvesEffect(VulkanContext& ctx) {
        for (auto& pts : points_) pts = {{0.f, 0.f}, {1.f, 1.f}};
        init(ctx, "shaders/fullscreen.vert.spv", "shaders/curves.frag.spv",
             /*pushSize=*/0, "curves", /*extraCombinedSamplers=*/1);
    }
    ~CurvesEffect() override = default;

    bool setCurvePoints(int channel, std::vector<std::pair<float, float>> pts) override {
        if (channel < 0 || channel >= kChannelCount) return false;
        if (pts.size() < 2) pts = {{0.f, 0.f}, {1.f, 1.f}};
        if (pts.size() > (size_t)kMaxPoints) pts.resize(kMaxPoints);
        std::sort(pts.begin(), pts.end(), [](auto& a, auto& b){ return a.first < b.first; });
        points_[channel] = std::move(pts);
        dirty_ = true;
        return true;
    }

    bool getCurvePoints(int channel, std::vector<std::pair<float, float>>* outPoints) const override {
        if (channel < 0 || channel >= kChannelCount || !outPoints) return false;
        *outPoints = points_[channel];
        return true;
    }

    void fillParams(TimeUs, void*) override {} // sin push-constants, ver shader

    void apply(VkCommandBuffer cmd, GpuImage& in, GpuImage& out,
              DescriptorPool& pool, TimeUs) override {
        if (!isValid()) { fallbackCopy(cmd, in, out); return; } // pipeline rota → passthrough
        if (dirty_) { rebakeLut(); dirty_ = false; }
        if (!lut_ || !lut_->image) { // LUT no disponible: passthrough limpio
            fallbackCopy(cmd, in, out);
            return;
        }

        VkDescriptorSet set = pool.alloc(prog_->dsl);
        // FIX (auditoría 2026-09-06): faltaba el check que LutEffect/BlurEffect
        // sí tienen — pool agotado (256 sets/frame con multicapa+blur) daba
        // vkUpdateDescriptorSets con dstSet=VK_NULL_HANDLE.
        if (set == VK_NULL_HANDLE) { fallbackCopy(cmd, in, out); return; } // pool agotado
        VkDescriptorImageInfo infos[2] = {
            {prog_->sampler, in.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
            {prog_->sampler, lut_->view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
        };
        VkWriteDescriptorSet writes[2]{};
        for (int i = 0; i < 2; i++) {
            writes[i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
            writes[i].dstSet = set;
            writes[i].dstBinding = i;
            writes[i].descriptorCount = 1;
            writes[i].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
            writes[i].pImageInfo = &infos[i];
        }
        vkUpdateDescriptorSets(ctx_->device(), 2, writes, 0, nullptr);


        in.transition(cmd, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        out.transition(cmd, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);

        VkRenderingAttachmentInfo att{};
        att.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
        att.imageView = out.view;
        att.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        att.loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        att.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        VkRenderingInfo ri{};
        ri.sType = VK_STRUCTURE_TYPE_RENDERING_INFO;
        ri.renderArea = {{0, 0}, {out.width, out.height}};
        ri.layerCount = 1; ri.colorAttachmentCount = 1; ri.pColorAttachments = &att;

        vkCmdBeginRendering(cmd, &ri);
        VkViewport vp{0, 0, float(out.width), float(out.height), 0.f, 1.f};
        vkCmdSetViewport(cmd, 0, 1, &vp);
        VkRect2D sc{{0, 0}, {out.width, out.height}};
        vkCmdSetScissor(cmd, 0, 1, &sc);
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, prog_->pipeline);
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, prog_->layout,
                                0, 1, &set, 0, nullptr);
        vkCmdDraw(cmd, 3, 1, 0, 0);
        vkCmdEndRendering(cmd);
    }

    std::unique_ptr<EffectNode> clone() const override {
        auto copy = std::make_unique<CurvesEffect>(*ctx_);
        copy->points_ = points_;
        if (copy->points_ == points_) {
            // La curva no cambia: se COMPARTE la LUT ya horneada. Antes cada
            // clon re-horneaba la suya (100 clones en el historial = 100 LUT
            // y 100 horneados por deshacer).
            copy->lut_ = lut_;
            copy->dirty_ = false;
        } else {
            copy->dirty_ = true; // curva distinta: necesita la suya
        }
        copy->regionStartUs = regionStartUs;
        copy->regionEndUs = regionEndUs;
        copy->regionId = regionId;
        return copy;
    }

private:
    // Mismo spline Catmull-Rom por tramos que el resto del motor de
    // referencia usa para curvas de tono — algoritmo estándar de gráficos,
    // implementación propia para este pipeline (CPU, no GLSL: acá se hornea
    // una vez a LUT en vez de evaluarse por-pixel en el shader).
    // La curva vive en core/timeline/curves.h: la usa también el editor de
    // curvas de la interfaz (la llama por QML), para que el panel y el motor
    // no puedan discrepar.

    static constexpr uint32_t kLutSize = 256;

    // Libera la LUT propia (si la tiene).
    void destroyLut() { lut_.reset(); }

    void rebakeLut() {
        // Compone Master primero (afecta los 3 canales por igual), después
        // cada canal individual — mismo orden que Lightroom/Photoshop.
        std::vector<uint8_t> texels(kLutSize * 4);
        for (uint32_t i = 0; i < kLutSize; i++) {
            float x = float(i) / float(kLutSize - 1);
            float m = dcore::evalCurve(points_[kMaster], x);
            float r = dcore::evalCurve(points_[kRed], m);
            float g = dcore::evalCurve(points_[kGreen], m);
            float b = dcore::evalCurve(points_[kBlue], m);
            texels[i * 4 + 0] = (uint8_t)std::clamp(r * 255.f, 0.f, 255.f);
            texels[i * 4 + 1] = (uint8_t)std::clamp(g * 255.f, 0.f, 255.f);
            texels[i * 4 + 2] = (uint8_t)std::clamp(b * 255.f, 0.f, 255.f);
            texels[i * 4 + 3] = 255;
        }
        uploadLut(texels);
    }

    void uploadLut(const std::vector<uint8_t>& texels) {
        VkDevice dev = ctx_->device();
        if (!lut_) lut_ = std::make_shared<SharedLut>();
        if (!lut_->image) {
            lut_->dev = dev;
            VkImageCreateInfo ici{};
            ici.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
            ici.imageType = VK_IMAGE_TYPE_2D;
            ici.format = VK_FORMAT_R8G8B8A8_UNORM;
            ici.extent = {kLutSize, 1, 1};
            ici.mipLevels = 1; ici.arrayLayers = 1;
            ici.samples = VK_SAMPLE_COUNT_1_BIT;
            ici.tiling = VK_IMAGE_TILING_OPTIMAL;
            ici.usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
            ici.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
            if (vkCreateImage(dev, &ici, nullptr, &lut_->image) != VK_SUCCESS) { lut_.reset(); return; }

            VkMemoryRequirements req;
            vkGetImageMemoryRequirements(dev, lut_->image, &req);
            VkMemoryAllocateInfo mai{};
            mai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
            mai.allocationSize = req.size;
            mai.memoryTypeIndex = ctx_->findMemoryType(req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
            if (mai.memoryTypeIndex == UINT32_MAX ||
                vkAllocateMemory(dev, &mai, nullptr, &lut_->mem) != VK_SUCCESS ||
                vkBindImageMemory(dev, lut_->image, lut_->mem, 0) != VK_SUCCESS) { destroyLut(); return; }

            VkImageViewCreateInfo vci{};
            vci.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
            vci.image = lut_->image;
            vci.viewType = VK_IMAGE_VIEW_TYPE_2D;
            vci.format = VK_FORMAT_R8G8B8A8_UNORM;
            vci.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
            if (vkCreateImageView(dev, &vci, nullptr, &lut_->view) != VK_SUCCESS) { destroyLut(); return; }
        }

        // Staging buffer chico (256*4 bytes) — crear/destruir por rebake es
        // aceptable: esto corre solo al soltar el gesto de edición de curva,
        // no en el hot path de cada frame.
        VkBuffer staging = VK_NULL_HANDLE;
        VkDeviceMemory stagingMem = VK_NULL_HANDLE;
        VkDeviceSize size = texels.size();
        VkBufferCreateInfo bci{};
        bci.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
        bci.size = size;
        bci.usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
        bci.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
        if (vkCreateBuffer(dev, &bci, nullptr, &staging) != VK_SUCCESS) return;
        VkMemoryRequirements breq;
        vkGetBufferMemoryRequirements(dev, staging, &breq);
        VkMemoryAllocateInfo bmai{};
        bmai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
        bmai.allocationSize = breq.size;
        bmai.memoryTypeIndex = ctx_->findMemoryType(breq.memoryTypeBits,
            VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
        if (bmai.memoryTypeIndex == UINT32_MAX ||
            vkAllocateMemory(dev, &bmai, nullptr, &stagingMem) != VK_SUCCESS ||
            vkBindBufferMemory(dev, staging, stagingMem, 0) != VK_SUCCESS) {
            vkDestroyBuffer(dev, staging, nullptr);
            if (stagingMem) vkFreeMemory(dev, stagingMem, nullptr);
            return;
        }
        void* mapped = nullptr;
        if (vkMapMemory(dev, stagingMem, 0, size, 0, &mapped) != VK_SUCCESS) {
            vkDestroyBuffer(dev, staging, nullptr);
            vkFreeMemory(dev, stagingMem, nullptr);
            return;
        }
        std::memcpy(mapped, texels.data(), (size_t)size);
        vkUnmapMemory(dev, stagingMem);

        VkCommandBuffer cmd = ctx_->beginOneShot();
        VkImageMemoryBarrier2 toDst{};
        toDst.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2;
        toDst.srcStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
        toDst.dstStageMask = VK_PIPELINE_STAGE_2_COPY_BIT;
        toDst.dstAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
        toDst.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        toDst.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        toDst.image = lut_->image;
        toDst.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        VkDependencyInfo dep1{};
        dep1.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO;
        dep1.imageMemoryBarrierCount = 1; dep1.pImageMemoryBarriers = &toDst;
        vkCmdPipelineBarrier2(cmd, &dep1);

        VkBufferImageCopy copy{};
        copy.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        copy.imageExtent = {kLutSize, 1, 1};
        vkCmdCopyBufferToImage(cmd, staging, lut_->image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &copy);

        VkImageMemoryBarrier2 toRead{};
        toRead.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2;
        toRead.srcStageMask = VK_PIPELINE_STAGE_2_COPY_BIT;
        toRead.srcAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
        toRead.dstStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
        toRead.dstAccessMask = VK_ACCESS_2_SHADER_READ_BIT;
        toRead.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        toRead.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        toRead.image = lut_->image;
        toRead.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        VkDependencyInfo dep2{};
        dep2.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO;
        dep2.imageMemoryBarrierCount = 1; dep2.pImageMemoryBarriers = &toRead;
        vkCmdPipelineBarrier2(cmd, &dep2);

        ctx_->endOneShot(cmd); // submit + wait + free — ver nota en vulkan_context.h

        vkDestroyBuffer(dev, staging, nullptr);
        vkFreeMemory(dev, stagingMem, nullptr);
    }

    std::array<std::vector<std::pair<float, float>>, kChannelCount> points_;
    bool dirty_ = true;
    std::shared_ptr<SharedLut> lut_;   // compartida entre clones con la misma curva
};

// Fase U: LUT de color real ("identity strip" tipo Hald CLUT, ver
// shaders/lut.frag para el formato exacto esperado — nivel 8, 512x512,
// grid 8x8 de tiles de 64x64). Estructuralmente calcado de CurvesEffect de
// arriba (misma idea: textura auxiliar horneada/subida vía staging buffer,
// mismo patrón extraCombinedSamplers=1) — la diferencia real es que acá la
// textura NO se hornea en C++ desde puntos de control, sino que llega ya
// hecha desde Kotlin (la imagen que el usuario importó), y su tamaño es
// dinámico (el de la imagen importada) en vez de fijo 256x1.
class LutEffect : public GpuEffectNode {
public:
    Property<float> intensity{1.f};

    explicit LutEffect(VulkanContext& ctx) {
        init(ctx, "shaders/fullscreen.vert.spv", "shaders/lut.frag.spv",
             /*pushSize=*/sizeof(float), "lut", /*extraCombinedSamplers=*/1);
        addParam("intensity", &intensity);
    }
    ~LutEffect() override = default;

    bool setLutImage(const std::vector<uint8_t>& rgba, uint32_t w, uint32_t h) override {
        // FIX (auditoría 2026-09-06): lut.frag hardcodea GRID=8 / LEVELS=64 →
        // el muestreo solo es correcto para un Hald de 512x512 exacto. Antes
        // se aceptaba cualquier tamaño y una LUT de otra dimensión producía
        // colores corruptos (out-of-range uv en el strip 2D) en vez de un
        // rechazo claro. Deben mantenerse en sync con shaders/lut.frag.
        constexpr uint32_t kLutGrid = 8;    // == GRID en lut.frag
        constexpr uint32_t kLutLevels = 64; // == LEVELS en lut.frag
        constexpr uint32_t kLutSize = kLutGrid * kLutLevels; // 512
        if (w != kLutSize || h != kLutSize) {
            LOGW("LutEffect: LUT %ux%u rechazada — lut.frag requiere Hald %ux%u (GRID=%u, LEVELS=%u)",
                 w, h, kLutSize, kLutSize, kLutGrid, kLutLevels);
            return false;
        }
        if (rgba.size() < size_t(w) * h * 4) return false;
        uploadLut(rgba, w, h);
        if (lut_ && lut_->image) {
            // M17 (auditoría): cachear los bytes crudos para poder re-subirlos
            // en clone() — cada instancia necesita su PROPIO VkImage (no se
            // puede compartir el handle entre clones: el dueño original y el
            // clon se destruyen independientemente y uno liberaría recursos
            // Vulkan que el otro sigue usando).
            lutRgbaCache_ = rgba;
            lutCacheW_ = w; lutCacheH_ = h;
        }
        return lut_ && lut_->image != VK_NULL_HANDLE;
    }

    void fillParams(TimeUs t, void* out) override {
        *static_cast<float*>(out) = intensity.evaluate(t);
    }

    void apply(VkCommandBuffer cmd, GpuImage& in, GpuImage& out,
              DescriptorPool& pool, TimeUs t) override {
        if (!isValid()) { fallbackCopy(cmd, in, out); return; } // pipeline rota → passthrough
        if (!lut_ || !lut_->image) { // sin LUT subida todavía: passthrough limpio
            fallbackCopy(cmd, in, out);
            return;
        }

        VkDescriptorSet set = pool.alloc(prog_->dsl);
        if (set == VK_NULL_HANDLE) { fallbackCopy(cmd, in, out); return; } // pool agotado
        VkDescriptorImageInfo infos[2] = {
            {prog_->sampler, in.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
            {prog_->sampler, lut_->view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
        };
        VkWriteDescriptorSet writes[2]{};
        for (int i = 0; i < 2; i++) {
            writes[i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
            writes[i].dstSet = set;
            writes[i].dstBinding = i;
            writes[i].descriptorCount = 1;
            writes[i].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
            writes[i].pImageInfo = &infos[i];
        }
        vkUpdateDescriptorSets(ctx_->device(), 2, writes, 0, nullptr);

        in.transition(cmd, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        out.transition(cmd, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);

        VkRenderingAttachmentInfo att{};
        att.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
        att.imageView = out.view;
        att.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        att.loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        att.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        VkRenderingInfo ri{};
        ri.sType = VK_STRUCTURE_TYPE_RENDERING_INFO;
        ri.renderArea = {{0, 0}, {out.width, out.height}};
        ri.layerCount = 1; ri.colorAttachmentCount = 1; ri.pColorAttachments = &att;

        vkCmdBeginRendering(cmd, &ri);
        VkViewport vp{0, 0, float(out.width), float(out.height), 0.f, 1.f};
        vkCmdSetViewport(cmd, 0, 1, &vp);
        VkRect2D sc{{0, 0}, {out.width, out.height}};
        vkCmdSetScissor(cmd, 0, 1, &sc);
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, prog_->pipeline);
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, prog_->layout,
                                0, 1, &set, 0, nullptr);
        float push = intensity.evaluate(t);
        vkCmdPushConstants(cmd, prog_->layout, VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(float), &push);
        vkCmdDraw(cmd, 3, 1, 0, 0);
        vkCmdEndRendering(cmd);
    }

    std::unique_ptr<EffectNode> clone() const override {
        auto copy = std::make_unique<LutEffect>(*ctx_);
        copy->assetPath = assetPath;
        copy->intensity = intensity;
        // M17 (auditoría): antes el clone NO copiaba lutImage_/lutView_/
        // lutMem_ ni marcaba dirty — el efecto clonado degradaba a
        // passthrough (fallbackCopy) hasta que Kotlin volviera a llamar
        // setLutImage explícitamente. Re-subir la LUT cacheada al clon para
        // que arranque con el mismo look, igual que CurvesEffect::clone().
        if (!lutRgbaCache_.empty()) {
            // La LUT no cambia: se COMPARTE la imagen ya subida (antes cada
            // clon la volvía a subir: con 100 pasos de deshacer, 100 subidas).
            if (lut_ && lut_->image && lutCacheW_ == lutW_ && lutCacheH_ == lutH_) {
                copy->lut_ = lut_;
                copy->lutW_ = lutW_;
                copy->lutH_ = lutH_;
                copy->lutRgbaCache_ = lutRgbaCache_;
                copy->lutCacheW_ = lutCacheW_;
                copy->lutCacheH_ = lutCacheH_;
            } else {
                copy->setLutImage(lutRgbaCache_, lutCacheW_, lutCacheH_);
            }
        }
        return copy;
    }

private:
    // Libera la LUT propia (si la tiene).
    void destroyLut() { lut_.reset(); lutW_ = 0; lutH_ = 0; }

    void uploadLut(const std::vector<uint8_t>& rgba, uint32_t w, uint32_t h) {
        VkDevice dev = ctx_->device();
        if (lut_ && lut_->image && (lutW_ != w || lutH_ != h)) destroyLut();
        lutW_ = w; lutH_ = h;

        if (!lut_) lut_ = std::make_shared<SharedLut>();
        if (!lut_->image) {
            lut_->dev = dev;
            VkImageCreateInfo ici{};
            ici.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
            ici.imageType = VK_IMAGE_TYPE_2D;
            ici.format = VK_FORMAT_R8G8B8A8_UNORM;
            ici.extent = {w, h, 1};
            ici.mipLevels = 1; ici.arrayLayers = 1;
            ici.samples = VK_SAMPLE_COUNT_1_BIT;
            ici.tiling = VK_IMAGE_TILING_OPTIMAL;
            ici.usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
            ici.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
            if (vkCreateImage(dev, &ici, nullptr, &lut_->image) != VK_SUCCESS) { lut_.reset(); return; }

            VkMemoryRequirements req;
            vkGetImageMemoryRequirements(dev, lut_->image, &req);
            VkMemoryAllocateInfo mai{};
            mai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
            mai.allocationSize = req.size;
            mai.memoryTypeIndex = ctx_->findMemoryType(req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
            if (mai.memoryTypeIndex == UINT32_MAX ||
                vkAllocateMemory(dev, &mai, nullptr, &lut_->mem) != VK_SUCCESS ||
                vkBindImageMemory(dev, lut_->image, lut_->mem, 0) != VK_SUCCESS) { destroyLut(); return; }

            VkImageViewCreateInfo vci{};
            vci.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
            vci.image = lut_->image;
            vci.viewType = VK_IMAGE_VIEW_TYPE_2D;
            vci.format = VK_FORMAT_R8G8B8A8_UNORM;
            vci.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
            if (vkCreateImageView(dev, &vci, nullptr, &lut_->view) != VK_SUCCESS) { destroyLut(); return; }
        }

        VkBuffer staging = VK_NULL_HANDLE;
        VkDeviceMemory stagingMem = VK_NULL_HANDLE;
        VkDeviceSize size = VkDeviceSize(w) * h * 4;
        VkBufferCreateInfo bci{};
        bci.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
        bci.size = size;
        bci.usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
        bci.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
        if (vkCreateBuffer(dev, &bci, nullptr, &staging) != VK_SUCCESS) return;
        VkMemoryRequirements breq;
        vkGetBufferMemoryRequirements(dev, staging, &breq);
        VkMemoryAllocateInfo bmai{};
        bmai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
        bmai.allocationSize = breq.size;
        bmai.memoryTypeIndex = ctx_->findMemoryType(breq.memoryTypeBits,
            VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
        if (bmai.memoryTypeIndex == UINT32_MAX ||
            vkAllocateMemory(dev, &bmai, nullptr, &stagingMem) != VK_SUCCESS ||
            vkBindBufferMemory(dev, staging, stagingMem, 0) != VK_SUCCESS) {
            vkDestroyBuffer(dev, staging, nullptr);
            if (stagingMem) vkFreeMemory(dev, stagingMem, nullptr);
            return;
        }
        void* mapped = nullptr;
        if (vkMapMemory(dev, stagingMem, 0, size, 0, &mapped) != VK_SUCCESS) {
            vkDestroyBuffer(dev, staging, nullptr);
            vkFreeMemory(dev, stagingMem, nullptr);
            return;
        }
        std::memcpy(mapped, rgba.data(), (size_t)size);
        vkUnmapMemory(dev, stagingMem);

        VkCommandBuffer cmd = ctx_->beginOneShot();
        VkImageMemoryBarrier2 toDst{};
        toDst.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2;
        toDst.srcStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
        toDst.dstStageMask = VK_PIPELINE_STAGE_2_COPY_BIT;
        toDst.dstAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
        toDst.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        toDst.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        toDst.image = lut_->image;
        toDst.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        VkDependencyInfo dep1{};
        dep1.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO;
        dep1.imageMemoryBarrierCount = 1; dep1.pImageMemoryBarriers = &toDst;
        vkCmdPipelineBarrier2(cmd, &dep1);

        VkBufferImageCopy copy{};
        copy.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        copy.imageExtent = {w, h, 1};
        vkCmdCopyBufferToImage(cmd, staging, lut_->image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &copy);

        VkImageMemoryBarrier2 toRead{};
        toRead.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2;
        toRead.srcStageMask = VK_PIPELINE_STAGE_2_COPY_BIT;
        toRead.srcAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
        toRead.dstStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
        toRead.dstAccessMask = VK_ACCESS_2_SHADER_READ_BIT;
        toRead.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        toRead.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        toRead.image = lut_->image;
        toRead.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        VkDependencyInfo dep2{};
        dep2.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO;
        dep2.imageMemoryBarrierCount = 1; dep2.pImageMemoryBarriers = &toRead;
        vkCmdPipelineBarrier2(cmd, &dep2);

        ctx_->endOneShot(cmd);

        vkDestroyBuffer(dev, staging, nullptr);
        vkFreeMemory(dev, stagingMem, nullptr);
    }

    std::shared_ptr<SharedLut> lut_;   // compartida entre clones con la misma curva
    uint32_t lutW_ = 0, lutH_ = 0;
    // M17: copia CPU de la LUT subida, solo para poder re-subirla en clone().
    std::vector<uint8_t> lutRgbaCache_;
    uint32_t lutCacheW_ = 0, lutCacheH_ = 0;
};

// ESCRITORIO · mate de seguimiento (ver shaders/matte_composite.frag). Como
// MaskCompositeEffect pero con el modo (alfa / luminancia, normal / invertido).
class MatteCompositeEffect : public GpuEffectNode {
public:
    Property<float> mode{1.f};
    // El mismo nodo (capa + segunda textura + modo) sirve para los modos de
    // fusión por shader: blend_composite.frag, segunda textura = el fondo.
    explicit MatteCompositeEffect(VulkanContext& ctx, const char* frag = "shaders/matte_composite.frag.spv",
                                  const char* name = "matte_composite") {
        init(ctx, "shaders/fullscreen.vert.spv", frag,
             sizeof(float), name, /*extraCombinedSamplers=*/1);
        addParam("mode", &mode);
    }
    void fillParams(TimeUs t, void* out) override { *static_cast<float*>(out) = mode.evaluate(t); }
    void setMaskView(VkImageView view, VkSampler sampler) override { maskView_ = view; maskSampler_ = sampler; }
    void apply(VkCommandBuffer cmd, GpuImage& in, GpuImage& out, DescriptorPool& pool, TimeUs t) override {
        if (!isValid() || !maskView_) { fallbackCopy(cmd, in, out); return; }
        VkDescriptorSet set = pool.alloc(prog_->dsl);
        if (set == VK_NULL_HANDLE) { fallbackCopy(cmd, in, out); return; }
        VkDescriptorImageInfo infos[2] = {
            {prog_->sampler, in.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
            {prog_->sampler, maskView_, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
        };
        VkWriteDescriptorSet writes[2]{};
        for (int i = 0; i < 2; i++) {
            writes[i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
            writes[i].dstSet = set;
            writes[i].dstBinding = i;
            writes[i].descriptorCount = 1;
            writes[i].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
            writes[i].pImageInfo = &infos[i];
        }
        vkUpdateDescriptorSets(ctx_->device(), 2, writes, 0, nullptr);
        in.transition(cmd, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        out.transition(cmd, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
        VkRenderingAttachmentInfo att{};
        att.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
        att.imageView = out.view;
        att.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        att.loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        att.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        VkRenderingInfo ri{};
        ri.sType = VK_STRUCTURE_TYPE_RENDERING_INFO;
        ri.renderArea = {{0, 0}, {out.width, out.height}};
        ri.layerCount = 1; ri.colorAttachmentCount = 1; ri.pColorAttachments = &att;
        vkCmdBeginRendering(cmd, &ri);
        VkViewport vp{0, 0, float(out.width), float(out.height), 0.f, 1.f};
        vkCmdSetViewport(cmd, 0, 1, &vp);
        VkRect2D sc{{0, 0}, {out.width, out.height}};
        vkCmdSetScissor(cmd, 0, 1, &sc);
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, prog_->pipeline);
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, prog_->layout, 0, 1, &set, 0, nullptr);
        float pc = 0; fillParams(t, &pc);
        vkCmdPushConstants(cmd, prog_->layout, VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(float), &pc);
        vkCmdDraw(cmd, 3, 1, 0, 0);
        vkCmdEndRendering(cmd);
        maskView_ = VK_NULL_HANDLE;
    }
private:
    VkImageView maskView_ = VK_NULL_HANDLE;
    VkSampler maskSampler_ = VK_NULL_HANDLE;
};


// ESCRITORIO · Fusión por shader: los 32 modos de After Effects
// (shaders/blend_composite.frag). El bloque push lleva el modo y el tiempo
// (para Disolver bailando); el efecto mate usa un bloque de 1 float, así que
// esta clase es aparte.
class BlendCompositeEffect : public GpuEffectNode {
public:
    Property<float> mode{0.f};

    explicit BlendCompositeEffect(VulkanContext& ctx) {
        init(ctx, "shaders/fullscreen.vert.spv", "shaders/blend_composite.frag.spv",
             /*pushSize=*/sizeof(float) * 2, "blend_composite", /*extraCombinedSamplers=*/1);
        addParam("mode", &mode);
    }
    void fillParams(TimeUs t, void* out) override {
        float* p = static_cast<float*>(out);
        p[0] = mode.evaluate(t);
        p[1] = float(double(t) / 1e6);   // segundos, para Disolver bailando
    }
    void setMaskView(VkImageView view, VkSampler sampler) override { maskView_ = view; maskSampler_ = sampler; }
    void apply(VkCommandBuffer cmd, GpuImage& in, GpuImage& out, DescriptorPool& pool, TimeUs t) override {
        if (!isValid() || !maskView_) { fallbackCopy(cmd, in, out); return; }
        VkDescriptorSet set = pool.alloc(prog_->dsl);
        if (set == VK_NULL_HANDLE) { fallbackCopy(cmd, in, out); return; }
        VkDescriptorImageInfo infos[2] = {
            {prog_->sampler, in.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
            {prog_->sampler, maskView_, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
        };
        VkWriteDescriptorSet writes[2]{};
        for (int i = 0; i < 2; i++) {
            writes[i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
            writes[i].dstSet = set;
            writes[i].dstBinding = i;
            writes[i].descriptorCount = 1;
            writes[i].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
            writes[i].pImageInfo = &infos[i];
        }
        vkUpdateDescriptorSets(ctx_->device(), 2, writes, 0, nullptr);
        in.transition(cmd, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        out.transition(cmd, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
        VkRenderingAttachmentInfo att{};
        att.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
        att.imageView = out.view;
        att.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        att.loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        att.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        VkRenderingInfo ri{};
        ri.sType = VK_STRUCTURE_TYPE_RENDERING_INFO;
        ri.renderArea = {{0, 0}, {out.width, out.height}};
        ri.layerCount = 1; ri.colorAttachmentCount = 1; ri.pColorAttachments = &att;
        vkCmdBeginRendering(cmd, &ri);
        VkViewport vp{0, 0, float(out.width), float(out.height), 0.f, 1.f};
        vkCmdSetViewport(cmd, 0, 1, &vp);
        VkRect2D sc{{0, 0}, {out.width, out.height}};
        vkCmdSetScissor(cmd, 0, 1, &sc);
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, prog_->pipeline);
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, prog_->layout, 0, 1, &set, 0, nullptr);
        float pc[2] = {0.f, 0.f}; fillParams(t, pc);
        vkCmdPushConstants(cmd, prog_->layout, VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(pc), pc);
        vkCmdDraw(cmd, 3, 1, 0, 0);
        vkCmdEndRendering(cmd);
        maskView_ = VK_NULL_HANDLE;
    }
private:
    VkImageView maskView_ = VK_NULL_HANDLE;
    VkSampler maskSampler_ = VK_NULL_HANDLE;
};


// ESCRITORIO · Pasado de display (HDR → pantalla). Ver
// shaders/display_transform.frag.
//
// El lienzo de trabajo guarda los valores ENCABEZADOS de la fuente. Para sRGB
// eso es lo que se muestra; para una fuente PQ (ST 2084) o HLG (BT.2100), no:
// se veía lavada. Este efecto deshace la curva, mapea los tonos y vuelve a
// codificar a sRGB.
//
// El lienzo es de 8 bits, así que esto NO da margen HDR real: arregla el
// COLOR, no el rango dinámico. El espacio de trabajo flotante es la fase 4.
class DisplayTransformEffect : public GpuEffectNode {
public:
    Property<float> transfer{0.f};    // 0 sRGB · 1 PQ · 2 HLG
    Property<float> whitePoint{4.f};   // del mapeo de tonos
    Property<float> exposure{0.f};     // stops

    explicit DisplayTransformEffect(VulkanContext& ctx,
                                    VkFormat format = VK_FORMAT_R8G8B8A8_UNORM,
                                    const char* key = "display_transform") {
        // El display escribe en la pantalla: 8 bits, aunque el lienzo de
        // trabajo sea flotante. La exportación a 10 bits usa una variante
        // que escribe en R16G16B16A16_UNORM.
        init(ctx, "shaders/fullscreen.vert.spv", "shaders/display_transform.frag.spv",
             sizeof(float) * 3, key, 0, nullptr, format);
        addParam("transfer", &transfer);
        addParam("whitePoint", &whitePoint);
        addParam("exposure", &exposure);
    }
    void fillParams(TimeUs t, void* out) override {
        float* p = static_cast<float*>(out);
        p[0] = transfer.evaluate(t);
        p[1] = whitePoint.evaluate(t);
        p[2] = exposure.evaluate(t);
    }
};

class MaskCompositeEffect : public GpuEffectNode {
public:
    Property<float> mode{0.f};      // 0 sumar · 1 restar · 2 intersecar · 3 diferencia
    Property<float> opacity{1.f};   // opacidad de la máscara

    explicit MaskCompositeEffect(VulkanContext& ctx) {
        init(ctx, "shaders/fullscreen.vert.spv", "shaders/mask_composite.frag.spv",
             /*pushSize=*/sizeof(int) + sizeof(float), "mask_composite", /*extraCombinedSamplers=*/1);
        addParam("mode", &mode);
        addParam("opacity", &opacity);
    }
    void fillParams(TimeUs t, void* out) override {
        // int mode + float opacity (el shader los lee asi ✓).
        int* p = static_cast<int*>(out);
        p[0] = int(mode.evaluate(t) + 0.5f);
        *reinterpret_cast<float*>(p + 1) = opacity.evaluate(t);
    }

    void setMaskView(VkImageView view, VkSampler sampler) override { maskView_ = view; maskSampler_ = sampler; }

    void apply(VkCommandBuffer cmd, GpuImage& in, GpuImage& out,
              DescriptorPool& pool, TimeUs t) override {
        if (!isValid()) { fallbackCopy(cmd, in, out); return; }
        if (!maskView_) { fallbackCopy(cmd, in, out); return; }

        VkDescriptorSet set = pool.alloc(prog_->dsl);
        if (set == VK_NULL_HANDLE) { fallbackCopy(cmd, in, out); return; }
        VkDescriptorImageInfo infos[2] = {
            {prog_->sampler, in.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
            {prog_->sampler, maskView_, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
        };
        VkWriteDescriptorSet writes[2]{};
        for (int i = 0; i < 2; i++) {
            writes[i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
            writes[i].dstSet = set;
            writes[i].dstBinding = i;
            writes[i].descriptorCount = 1;
            writes[i].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
            writes[i].pImageInfo = &infos[i];
        }
        vkUpdateDescriptorSets(ctx_->device(), 2, writes, 0, nullptr);

        // Los push constants (modo y opacidad de la máscara ✓): este apply
        // pisa el de la base, así que los tiene que empujar él ✓.
        uint8_t pushBlock[kMaxPush] = {};
        fillParams(t, pushBlock);

        in.transition(cmd, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        out.transition(cmd, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);

        VkRenderingAttachmentInfo att{};
        att.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
        att.imageView = out.view;
        att.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        att.loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        att.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        VkRenderingInfo ri{};
        ri.sType = VK_STRUCTURE_TYPE_RENDERING_INFO;
        ri.renderArea = {{0, 0}, {out.width, out.height}};
        ri.layerCount = 1; ri.colorAttachmentCount = 1; ri.pColorAttachments = &att;

        vkCmdBeginRendering(cmd, &ri);
        VkViewport vp{0, 0, float(out.width), float(out.height), 0.f, 1.f};
        vkCmdSetViewport(cmd, 0, 1, &vp);
        VkRect2D sc{{0, 0}, {out.width, out.height}};
        vkCmdSetScissor(cmd, 0, 1, &sc);
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, prog_->pipeline);
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, prog_->layout,
                                0, 1, &set, 0, nullptr);
        if (prog_->pushSize > 0)
            vkCmdPushConstants(cmd, prog_->layout, VK_SHADER_STAGE_FRAGMENT_BIT, 0, uint32_t(prog_->pushSize), pushBlock);
        vkCmdDraw(cmd, 3, 1, 0, 0);
        vkCmdEndRendering(cmd);
        maskView_ = VK_NULL_HANDLE;
    }

private:
    VkImageView maskView_ = VK_NULL_HANDLE;
    VkSampler maskSampler_ = VK_NULL_HANDLE;
};

class MaskShapeEffect : public GpuEffectNode {
public:
    Property<float> type{0.f}, inverted{0.f}, feather{0.1f};
    Property<float> centerX{0.5f}, centerY{0.5f};
    Property<float> scaleX{1.f}, scaleY{1.f};
    Property<float> rotation{0.f};

    explicit MaskShapeEffect(VulkanContext& ctx) {
        init(ctx, "shaders/fullscreen.vert.spv", "shaders/mask_shape.frag.spv",
             sizeof(Params), "mask_shape");
        addParam("type", &type);
        addParam("inverted", &inverted);
        addParam("feather", &feather);
        addParam("centerX", &centerX);
        addParam("centerY", &centerY);
        addParam("scaleX", &scaleX);
        addParam("scaleY", &scaleY);
        addParam("rotation", &rotation);
    }
    void fillParams(TimeUs t, void* out) override {
        auto* p = static_cast<Params*>(out);
        p->type = type.evaluate(t);
        p->inverted = inverted.evaluate(t);
        p->feather = feather.evaluate(t);
        p->centerX = centerX.evaluate(t);
        p->centerY = centerY.evaluate(t);
        p->scaleX = scaleX.evaluate(t);
        p->scaleY = scaleY.evaluate(t);
        p->rotation = rotation.evaluate(t);
    }
private:
    struct Params { float type, inverted, feather, centerX, centerY, scaleX, scaleY, rotation; };
};

void registerProPack();
void registerGradePack();
void registerParticles();

void registerCatalog([[maybe_unused]] VulkanContext& ctx) {
    registerProPack();
    registerGradePack();
    registerParticles();
    EffectRegistry::reg("color_grade",   [](VulkanContext& c){ return std::make_unique<ColorGradeEffect>(c); });
    EffectRegistry::reg("vignette",      [](VulkanContext& c){ return std::make_unique<VignetteEffect>(c); });
    EffectRegistry::reg("round_corners", [](VulkanContext& c){ return std::make_unique<RoundCornersEffect>(c); });
    EffectRegistry::reg("chroma_key",    [](VulkanContext& c){ return std::make_unique<ChromaKeyEffect>(c); });
    EffectRegistry::reg("gaussian_blur", [](VulkanContext& c){ return std::make_unique<BlurEffect>(c); });
    EffectRegistry::reg("black_white",   [](VulkanContext& c){ return std::make_unique<BlackWhiteEffect>(c); });
    EffectRegistry::reg("sepia",         [](VulkanContext& c){ return std::make_unique<SepiaEffect>(c); });
    EffectRegistry::reg("cinematic",     [](VulkanContext& c){ return std::make_unique<CinematicEffect>(c); });
    EffectRegistry::reg("sharpen",       [](VulkanContext& c){ return std::make_unique<SharpenEffect>(c); });
    EffectRegistry::reg("film_grain",    [](VulkanContext& c){ return std::make_unique<FilmGrainEffect>(c); });
    EffectRegistry::reg("rgb_split",     [](VulkanContext& c){ return std::make_unique<RgbSplitEffect>(c); });
    EffectRegistry::reg("glitch_vhs",    [](VulkanContext& c){ return std::make_unique<GlitchVhsEffect>(c); });
    EffectRegistry::reg("pixelate",      [](VulkanContext& c){ return std::make_unique<PixelateEffect>(c); });
    EffectRegistry::reg("glow",          [](VulkanContext& c){ return std::make_unique<GlowEffect>(c); });
    EffectRegistry::reg("uv_warp",       [](VulkanContext& c){ return std::make_unique<UvWarpEffect>(c); });
    EffectRegistry::reg("hsl",           [](VulkanContext& c){ return std::make_unique<HslEffect>(c); });
    EffectRegistry::reg("curves",        [](VulkanContext& c){ return std::make_unique<CurvesEffect>(c); });
    EffectRegistry::reg("lut",           [](VulkanContext& c){ return std::make_unique<LutEffect>(c); });
    EffectRegistry::reg("mirror",        [](VulkanContext& c){ return std::make_unique<MirrorEffect>(c); });
    EffectRegistry::reg("kaleidoscope",  [](VulkanContext& c){ return std::make_unique<KaleidoscopeEffect>(c); });
    EffectRegistry::reg("edge_detect",   [](VulkanContext& c){ return std::make_unique<EdgeDetectEffect>(c); });
    EffectRegistry::reg("wave_warp",     [](VulkanContext& c){ return std::make_unique<WaveWarpEffect>(c); });
    EffectRegistry::reg("crt_tv",        [](VulkanContext& c){ return std::make_unique<CrtTvEffect>(c); });
    EffectRegistry::reg("color_invert",  [](VulkanContext& c){ return std::make_unique<ColorInvertEffect>(c); });
    EffectRegistry::reg("dream_blur",      [](VulkanContext& c){ return std::make_unique<DreamBlurEffect>(c); });
    EffectRegistry::reg("neon_outline",   [](VulkanContext& c){ return std::make_unique<NeonOutlineEffect>(c); });
    EffectRegistry::reg("duo_tone",       [](VulkanContext& c){ return std::make_unique<DuoToneEffect>(c); });
    EffectRegistry::reg("chromatic_shift",[](VulkanContext& c){ return std::make_unique<ChromaticShiftEffect>(c); });
    EffectRegistry::reg("old_film",       [](VulkanContext& c){ return std::make_unique<OldFilmEffect>(c); });
    EffectRegistry::reg("ripple",         [](VulkanContext& c){ return std::make_unique<RippleEffect>(c); });
    // Stylize / Distort — nuevos.
    EffectRegistry::reg("twirl",          [](VulkanContext& c){ return std::make_unique<TwirlEffect>(c); });
    EffectRegistry::reg("bulge",          [](VulkanContext& c){ return std::make_unique<BulgeEffect>(c); });
    EffectRegistry::reg("roughen",        [](VulkanContext& c){ return std::make_unique<RoughenEffect>(c); });
    EffectRegistry::reg("channel_mixer",  [](VulkanContext& c){ return std::make_unique<ChannelMixerEffect>(c); });
    EffectRegistry::reg("mesh_warp",      [](VulkanContext& c){ return std::make_unique<MeshWarpEffect>(c); });
    EffectRegistry::reg("channel_shuffle",[](VulkanContext& c){ return std::make_unique<ChannelShuffleEffect>(c); });
    EffectRegistry::reg("turbulent_displace", [](VulkanContext& c){ return std::make_unique<TurbulentDisplaceEffect>(c); });
    // Timewarp (efectos de tiempo): necesita el fotograma vecino, que el
    // dibujante le pide al decodificador.
    EffectRegistry::reg("time_warp",      [](VulkanContext& c){ return std::make_unique<TimeWarpEffect>(c); });
    EffectRegistry::reg("echo",           [](VulkanContext& c){ return std::make_unique<EchoEffect>(c); });
    EffectRegistry::reg("time_difference",[](VulkanContext& c){ return std::make_unique<TimeDifferenceEffect>(c); });
    EffectRegistry::reg("channel_grain",  [](VulkanContext& c){ return std::make_unique<ChannelGrainEffect>(c); });
    EffectRegistry::reg("motion_tile",    [](VulkanContext& c){ return std::make_unique<MotionTileEffect>(c); });
    EffectRegistry::reg("brush_strokes",  [](VulkanContext& c){ return std::make_unique<BrushStrokesEffect>(c); });
    EffectRegistry::reg("light_sweep",      [](VulkanContext& c){ return std::make_unique<LightSweepEffect>(c); });
    EffectRegistry::reg("directional_blur", [](VulkanContext& c){ return std::make_unique<DirectionalBlurEffect>(c); });
    EffectRegistry::reg("drop_shadow",      [](VulkanContext& c){ return std::make_unique<DropShadowEffect>(c); });
    EffectRegistry::reg("linear_wipe",      [](VulkanContext& c){ return std::make_unique<LinearWipeEffect>(c); });
    EffectRegistry::reg("venetian_blinds",  [](VulkanContext& c){ return std::make_unique<VenetianBlindsEffect>(c); });
    EffectRegistry::reg("bend_it",          [](VulkanContext& c){ return std::make_unique<BendItEffect>(c); });
    EffectRegistry::reg("light_wrap",       [](VulkanContext& c){ return std::make_unique<LightWrapEffect>(c); });
    EffectRegistry::reg("corner_pin",       [](VulkanContext& c){ return std::make_unique<CornerPinEffect>(c); });
    EffectRegistry::reg("bevel_alpha",      [](VulkanContext& c){ return std::make_unique<BevelAlphaEffect>(c); });
    EffectRegistry::reg("lens_flare",       [](VulkanContext& c){ return std::make_unique<LensFlareEffect>(c); });
    EffectRegistry::reg("radial_blur",      [](VulkanContext& c){ return std::make_unique<RadialBlurEffect>(c); });
    EffectRegistry::reg("cc_glass",         [](VulkanContext& c){ return std::make_unique<CCGlassEffect>(c); });
    EffectRegistry::reg("cc_light_burst",   [](VulkanContext& c){ return std::make_unique<CCLightBurstEffect>(c); });
    EffectRegistry::reg("cc_toner",         [](VulkanContext& c){ return std::make_unique<CCTonerEffect>(c); });
    EffectRegistry::reg("cc_page_turn",     [](VulkanContext& c){ return std::make_unique<CCPageTurnEffect>(c); });
    EffectRegistry::reg("cel_toon",         [](VulkanContext& c){ return std::make_unique<CelToonEffect>(c); });
    EffectRegistry::reg("ascii_art",      [](VulkanContext& c){ return std::make_unique<AsciiArtEffect>(c); });
    EffectRegistry::reg("heat_haze",      [](VulkanContext& c){ return std::make_unique<HeatHazeEffect>(c); });
    EffectRegistry::reg("filter_film_portra",   [](VulkanContext& c){ return std::make_unique<FilmPortraEffect>(c); });
    EffectRegistry::reg("filter_bleach_bypass", [](VulkanContext& c){ return std::make_unique<BleachBypassEffect>(c); });
    EffectRegistry::reg("filter_infrared",      [](VulkanContext& c){ return std::make_unique<InfraredEffect>(c); });
    EffectRegistry::reg("filter_day_night",     [](VulkanContext& c){ return std::make_unique<DayNightEffect>(c); });
    EffectRegistry::reg("filter_anime",         [](VulkanContext& c){ return std::make_unique<AnimeFilterEffect>(c); });
    // No se agrega vía addEffectToClip (Kotlin nunca pasa este nombre) — lo
    // instancia FrameRenderer directamente para modular capas por máscara.
    // Registrado igual en el EffectRegistry para reusar EffectRegistry::create
    // en vez de exponer la clase concreta fuera de este .cpp.
    EffectRegistry::reg("mask_composite", [](VulkanContext& c){ return std::make_unique<MaskCompositeEffect>(c); });
    // El refinado de la máscara en la GPU: lo instancia el dibujante ✓.
    EffectRegistry::reg("mask_refine", [](VulkanContext& c){ return std::make_unique<MaskRefineEffect>(c); });
    EffectRegistry::reg("dof_bokeh", [](VulkanContext& c){ return std::make_unique<DofBokehEffect>(c); });
    EffectRegistry::reg("deep_glow", [](VulkanContext& c){ return std::make_unique<DeepGlow2Effect>(c); });
    EffectRegistry::reg("saber", [](VulkanContext& c){ return std::make_unique<SaberEffect>(c); });
    EffectRegistry::reg("matte_composite", [](VulkanContext& c){ return std::make_unique<MatteCompositeEffect>(c); });
    EffectRegistry::reg("blend_composite", [](VulkanContext& c){
        return std::make_unique<BlendCompositeEffect>(c); });
    // Máscara paramétrica: SÍ se agrega vía addEffectToClip (Kotlin pasa
    // "mask_shape" en setClipMask) — a diferencia de mask_composite.
    EffectRegistry::reg("mask_shape", [](VulkanContext& c){ return std::make_unique<MaskShapeEffect>(c); });
    // El pasado de display lo instancia el dibujante, no el usuario.
    EffectRegistry::reg("display_transform", [](VulkanContext& c){ return std::make_unique<DisplayTransformEffect>(c); });
    // Variante de 16 bits por canal: la exportación de 10 bits lee este
    // destino (leer el lienzo flotante se cuelga en MoltenVK).
    EffectRegistry::reg("display_transform_wide", [](VulkanContext& c){
        return std::make_unique<DisplayTransformEffect>(c, VK_FORMAT_R16G16B16A16_UNORM, "display_transform_wide"); });
}

// La fábrica que ve el núcleo: crea el efecto con GPU a partir de su tipo.
namespace {
class GpuEffectFactory : public EffectFactory {
public:
    explicit GpuEffectFactory(VulkanContext& ctx) : ctx_(ctx) {}
    std::unique_ptr<EffectNode> create(const std::string& typeName) override {
        return EffectRegistry::create(typeName, ctx_);
    }
private:
    VulkanContext& ctx_;
};
} // namespace

void installEffectFactory(VulkanContext& ctx) {
    static GpuEffectFactory factory(ctx);
    setEffectFactory(&factory);
}

} // namespace dcore
