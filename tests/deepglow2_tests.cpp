// Deathcore Studio · Pruebas del núcleo puro de Deep Glow 2 (sin GPU).
#include "core/effects/deepglow2.h"
#include <cmath>
#include <cstdio>

using namespace dcore;

namespace {
int g_fail = 0;
int g_checks = 0;

void check(bool ok, const char* what) {
    ++g_checks;
    if (ok) return;
    ++g_fail;
    std::printf("[FALLO] %s\n", what);
}

void near(double got, double want, double tol, const char* what) {
    ++g_checks;
    if (std::fabs(got - want) <= tol) return;
    ++g_fail;
    std::printf("[FALLO] %s (obtenido %.6f, esperado %.6f +- %.6f)\n", what, got, want, tol);
}
} // namespace

int main() {
    // 1. Dimensiones de la pirámide y límite de niveles
    {
        DeepGlow2Params p{};
        const DeepGlow2Plan plan = planDeepGlow2(1920, 1080, p);
        check(plan.numLevels == DeepGlow2Plan::kMaxLevels, "1080p genera 6 niveles completos");
        check(plan.levels[0].width == 960 && plan.levels[0].height == 540, "nivel 0 es mitad de resolucion");
        check(plan.levels[1].width == 480 && plan.levels[1].height == 270, "nivel 1 es cuarto de resolucion");
        check(plan.levels[5].width == 30 && plan.levels[5].height == 16, "nivel 5 es 30x16");

        double wSum = 0.0;
        for (int i = 0; i < plan.numLevels; ++i) {
            wSum += plan.levels[i].weight;
            if (i > 0) check(plan.levels[i].weight < plan.levels[i - 1].weight, "peso decreciente por ley fisica");
        }
        near(wSum, 1.0, 1e-4, "suma de pesos normalizada = 1");
    }

    // 2. Resolución muy pequeña se detiene limpiamente
    {
        DeepGlow2Params p{};
        const DeepGlow2Plan tiny = planDeepGlow2(8, 8, p);
        check(tiny.numLevels >= 2 && tiny.numLevels < DeepGlow2Plan::kMaxLevels, "imagen 8x8 detiene piramide en <= 2x2");
        const DeepGlow2Plan zero = planDeepGlow2(0, 100, p);
        check(zero.numLevels == 0, "ancho 0 produce plan vacio");
    }

    // 3. Umbral suave cuadrático: acotado, monótono y continuo
    {
        near(deepGlow2SoftThreshold(0.f, 0.5f, 0.2f), 0.0, 1e-6, "luma 0 -> ganancia 0");
        near(deepGlow2SoftThreshold(0.2f, 0.5f, 0.2f), 0.0, 1e-6, "por debajo de knee -> 0");
        const float mid = deepGlow2SoftThreshold(0.5f, 0.5f, 0.4f);
        const float hi = deepGlow2SoftThreshold(0.9f, 0.5f, 0.4f);
        check(mid > 0.f && mid < hi && hi <= 1.f, "rampa monotona y acotada en [0, 1]");
    }

    // 4. Anamórfico: aspectRatio > 0 estira X > Y; aspectRatio < 0 estira Y > X
    {
        DeepGlow2Params h = deepGlow2Preset(2); // Anamórfico (+0.85)
        const DeepGlow2Plan ph = planDeepGlow2(1920, 1080, h);
        check(ph.levels[0].filterRadiusX > ph.levels[0].filterRadiusY * 2.f, "anamorfico horizontal estira X >> Y");

        DeepGlow2Params v = h;
        v.aspectRatio = -0.85f;
        const DeepGlow2Plan pv = planDeepGlow2(1920, 1080, v);
        check(pv.levels[0].filterRadiusY > pv.levels[0].filterRadiusX * 2.f, "anamorfico vertical estira Y >> X");
    }

    // 5. Presets distintos
    {
        const DeepGlow2Params p0 = deepGlow2Preset(0);
        const DeepGlow2Params p1 = deepGlow2Preset(1);
        const DeepGlow2Params p2 = deepGlow2Preset(2);
        const DeepGlow2Params p3 = deepGlow2Preset(3);
        check(p1.exposure > p0.exposure, "preset Neon mas intenso que Estudio");
        check(p2.aspectRatio > 0.5f, "preset Anamorfico tiene aspect horizontal");
        check(p3.radius > p0.radius, "preset Sueno tiene radio mayor");
    }

    std::printf("dcore_deepglow2_tests: %d/%d ok\n", g_checks - g_fail, g_checks);
    return g_fail ? 1 : 0;
}
