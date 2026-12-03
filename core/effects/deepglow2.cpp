#include "deepglow2.h"
#include <algorithm>
#include <cmath>

namespace dcore {

float deepGlow2SoftThreshold(float luma, float threshold, float smooth) {
    if (luma <= 0.f) return 0.f;
    const float th = std::clamp(threshold, 0.f, 1.f);
    const float sm = std::clamp(smooth, 0.f, 1.f);
    const float knee = std::max(sm * 0.5f, 1e-4f);
    const float low = th - knee;
    const float high = th + knee;
    if (luma <= low) return 0.f;
    if (luma >= high) {
        // Exceso relativo sobre el umbral para que el codo empalme de forma continua.
        const float rq = (high - low);
        const float softContribution = (rq * rq) / (4.f * knee);
        const float excess = std::max(luma - th, softContribution);
        return std::clamp(excess / std::max(luma, 1e-5f), 0.f, 1.f);
    }
    const float x = luma - low;
    const float contribution = (x * x) / (4.f * knee);
    return std::clamp(contribution / std::max(luma, 1e-5f), 0.f, 1.f);
}

DeepGlow2Plan planDeepGlow2(uint32_t srcW, uint32_t srcH, const DeepGlow2Params& p) {
    DeepGlow2Plan plan{};
    if (srcW == 0 || srcH == 0) return plan;

    const float radius = std::clamp(p.radius, 0.f, 300.f);
    const float falloff = std::clamp(p.falloff, 0.2f, 4.f);
    const float aspect = std::clamp(p.aspectRatio, -1.f, 1.f);

    // Base en mitad de resolución: captura la energía completa sin aliasing.
    uint32_t w = std::max(1u, srcW / 2u);
    uint32_t h = std::max(1u, srcH / 2u);

    // Radio base normalizado del filtro de subida (0.5..3.0 téxeles por octava).
    const float baseTent = 0.5f + 2.5f * std::clamp(radius / 300.f, 0.f, 1.f);
    // Anamórfico: aspect > 0 estira X y comprime Y; aspect < 0 hace lo contrario.
    const float scaleX = aspect >= 0.f ? (1.f + aspect * 1.35f) : std::max(0.25f, 1.f + aspect * 0.65f);
    const float scaleY = aspect <= 0.f ? (1.f - aspect * 1.35f) : std::max(0.25f, 1.f - aspect * 0.65f);

    float rawWeights[DeepGlow2Plan::kMaxLevels]{};
    float weightSum = 0.f;

    for (int i = 0; i < DeepGlow2Plan::kMaxLevels; ++i) {
        DeepGlow2Level& lv = plan.levels[i];
        lv.width = w;
        lv.height = h;
        const float octScale = 1.f + float(i) * 0.14f;
        lv.filterRadiusX = baseTent * octScale * scaleX;
        lv.filterRadiusY = baseTent * octScale * scaleY;

        // Ley de caída inversa: niveles más lejanos pierden energía según 1 / (1 + i)^falloff.
        const float raw = 1.f / std::pow(1.f + float(i), falloff);
        rawWeights[i] = raw;
        weightSum += raw;
        plan.numLevels = i + 1;

        if (w <= 2u && h <= 2u) break;
        w = std::max(1u, w / 2u);
        h = std::max(1u, h / 2u);
    }

    plan.totalWeight = std::max(weightSum, 1e-5f);
    for (int i = 0; i < plan.numLevels; ++i) {
        plan.levels[i].weight = rawWeights[i] / plan.totalWeight;
    }
    return plan;
}

DeepGlow2Params deepGlow2Preset(int index) {
    DeepGlow2Params p{};
    switch (index) {
        case 1: // Neón intenso
            p.radius = 96.f;
            p.exposure = 2.1f;
            p.threshold = 0.32f;
            p.thresholdSmooth = 0.35f;
            p.falloff = 1.15f;
            p.aspectRatio = 0.f;
            p.chromaticAb = 0.35f;
            p.tintR = 1.05f;
            p.tintG = 0.88f;
            p.tintB = 1.25f;
            p.unmult = 0.f;
            break;
        case 2: // Destello anamórfico
            p.radius = 140.f;
            p.exposure = 1.65f;
            p.threshold = 0.58f;
            p.thresholdSmooth = 0.20f;
            p.falloff = 1.45f;
            p.aspectRatio = 0.85f;
            p.chromaticAb = 0.45f;
            p.tintR = 0.85f;
            p.tintG = 1.02f;
            p.tintB = 1.25f;
            p.unmult = 0.f;
            break;
        case 3: // Sueño difuso
            p.radius = 180.f;
            p.exposure = 1.1f;
            p.threshold = 0.22f;
            p.thresholdSmooth = 0.65f;
            p.falloff = 0.85f;
            p.aspectRatio = 0.f;
            p.chromaticAb = 0.12f;
            p.tintR = 1.12f;
            p.tintG = 1.02f;
            p.tintB = 0.94f;
            p.unmult = 0.f;
            break;
        default: // 0: Estudio equilibrado
            break;
    }
    return p;
}

} // namespace dcore
