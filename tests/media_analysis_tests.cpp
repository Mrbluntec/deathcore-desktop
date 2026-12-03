// ESCRITORIO · Pruebas del análisis del material (núcleo puro).
//
// Aquí se decide qué es un plano y qué es un corte, y esas decisiones gobiernan
// la auto-edición: si un corte no se detecta, el montaje no corta donde
// debe; si un plano se puntúa mal, se recorta el trozo equivocado.
//
// Son matemáticas puras (sin GPU, sin decodificar nada): se puede comprobar
// con series de números escritas a mano, donde se sabe de antemano dónde
// está el corte y qué debe salir.
#include "../core/media/media_analysis.h"
#include <cmath>
#include <cstdio>
#include <vector>
using namespace dcore::media;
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
// Una serie de muestras: un plano quieto y luego un salto.
std::vector<Sample> serie(std::initializer_list<double> lumas) {
    std::vector<Sample> s;
    double t = 0;
    for (double l : lumas) {
        Sample x;
        x.t = t;
        x.luma = l;
        x.motion = 0;
        s.push_back(x);
        t += 1.0;
    }
    return s;
}
} // namespace
int main() {
    // ── La luminancia media ────────────────────────────────────────────────
    near(averageLuma({}), 0.0, 1e-9, "averageLuma: sin muestras vale 0");
    near(averageLuma(serie({0.2, 0.4, 0.6})), 0.4, 1e-9, "averageLuma: la media de las muestras");
    near(averageLuma(serie({0.0, 1.0})), 0.5, 1e-9, "averageLuma: dos muestras");

    // ── El brillo: cómo se mueve la luminancia a lo largo del material ────
    near(lumaSpread({}), 0.0, 1e-9, "lumaSpread: sin muestras vale 0");
    near(lumaSpread(serie({0.3, 0.3, 0.3})), 0.0, 1e-9, "lumaSpread: brillo constante = 0");
    near(lumaSpread(serie({0.2, 0.8})), 0.6, 1e-9, "lumaSpread: el recorrido del brillo");
    near(lumaSpread(serie({0.5, 0.1, 0.9})), 0.8, 1e-9, "lumaSpread: manda el máximo contra el mínimo");

    // ── El movimiento medio ────────────────────────────────────────────────
    near(meanMotion({}), 0.0, 1e-9, "meanMotion: sin muestras vale 0");
    {
        std::vector<Sample> s = serie({0.3, 0.3, 0.3, 0.3});
        s[1].motion = 0.2;
        s[2].motion = 0.6;
        near(meanMotion(s), 0.2, 1e-9, "meanMotion: la media de los cambios");
    }

    // ── Los cortes por salto de brillo ─────────────────────────────────────
    {
        const auto s = serie({0.2, 0.25, 0.9, 0.95});
        const auto cuts = detectCuts(s, 0.18);
        check(cuts.size() == size_t(1), "detectCuts: un solo corte por salto de brillo");
        if (cuts.size() == 1) near(cuts[0], 2.0, 1e-9, "detectCuts: el corte cae en la muestra que salta");
    }
    {
        const auto s = serie({0.2, 0.25, 0.3});
        check(detectCuts(s, 0.18).empty(), "detectCuts: sin salto no hay corte");
    }
    {
        const auto s = serie({0.2, 0.9});
        const auto cuts = detectCuts(s, 0.18);
        check(cuts.size() == size_t(1), "detectCuts: un salto fuerte abre un plano");
    }

    // ── Los cortes por CAMBIO de imagen (lo que mide la app de verdad) ─────
    {
        std::vector<Sample> s = serie({0.5, 0.5, 0.5, 0.5, 0.5});
        s[1].motion = 0.05;
        s[2].motion = 0.42;                      // aquí salta la imagen
        s[3].motion = 0.03;
        const auto cuts = detectMotionCuts(s, 0.10);
        check(cuts.size() == size_t(1), "detectMotionCuts: un solo corte por cambio de imagen");
        if (cuts.size() == 1) {
            near(cuts[0].t, 2.0, 1e-9, "detectMotionCuts: el corte cae en la muestra del salto");
            near(cuts[0].strength, 0.42, 1e-9, "detectMotionCuts: la fuerza es el cambio");
        }
    }
    {
        std::vector<Sample> s = serie({0.5, 0.5, 0.5});
        s[1].motion = 0.05;
        s[2].motion = 0.09;                      // por debajo del umbral
        check(detectMotionCuts(s, 0.10).empty(), "detectMotionCuts: por debajo del umbral no hay corte");
    }
    {
        // El brillo puede no cambiar y la imagen sí: el corte se ve igual.
        std::vector<Sample> s = serie({0.5, 0.5, 0.5});
        s[1].motion = 0.0;
        s[2].motion = 0.5;
        const auto cuts = detectMotionCuts(s, 0.10);
        check(cuts.size() == size_t(1), "detectMotionCuts: un corte sin salto de brillo también se ve");
        check(detectCuts(s, 0.18).empty(), "detectCuts: el mismo cambio NO es un corte por brillo");
    }
    {
        const auto s = serie({0.5, 0.5, 0.5});
        const std::vector<Sample> withMotion = [] {
            std::vector<Sample> v = serie({0.5, 0.5, 0.5});
            v[1].motion = 0.3;
            v[2].motion = 0.6;
            return v;
        }();
        const auto cuts = detectMotionCuts(withMotion, 0.10);
        const auto times = cutTimes(cuts);
        check(times.size() == cuts.size(), "cutTimes: un instante por corte");
        if (!times.empty()) near(times[0], 1.0, 1e-9, "cutTimes: el instante del corte");
    }

    // ── Los planos, con brillo y cambio ────────────────────────────────────
    {
        // Tres muestras de un plano quieto, un salto fuerte, tres más.
        std::vector<Sample> s = serie({0.30, 0.32, 0.34, 0.80, 0.82, 0.84});
        s[1].motion = 0.02;
        s[2].motion = 0.03;
        s[3].motion = 0.55;                      // el corte
        s[4].motion = 0.04;
        s[5].motion = 0.02;
        const auto cuts = cutTimes(detectMotionCuts(s, 0.10));
        const auto shots = scoreShotsByMotion(s, cuts);
        check(shots.size() == size_t(2), "scoreShotsByMotion: dos planos con un corte en medio");
        if (shots.size() == 2) {
            near(shots[0].start, 0.0, 1e-9, "scoreShotsByMotion: el primer plano empieza en la primera muestra");
            near(shots[0].end, 3.0, 1e-9, "scoreShotsByMotion: el primer plano acaba en el corte");
            near(shots[1].start, 3.0, 1e-9, "scoreShotsByMotion: el segundo plano empieza en el corte");
            near(shots[1].end, 5.0, 1e-9, "scoreShotsByMotion: el segundo plano acaba en la última muestra");
            check(shots[0].score >= 0.0 && shots[0].score <= 1.0, "scoreShotsByMotion: la puntuación está acotada");
            check(shots[0].bestFrom >= shots[0].start && shots[0].bestFrom <= shots[0].end,
                  "scoreShotsByMotion: el mejor momento cae dentro del plano");
            check(shots[0].bestTo >= shots[0].bestFrom, "scoreShotsByMotion: el mejor momento no termina antes de empezar");
        }
    }
    {
        // Un plano con mucha variedad de brillo y poco movimiento vale más que
        // uno plano y movido.
        std::vector<Sample> quieto = serie({0.10, 0.60, 0.20, 0.55});
        quieto[1].motion = 0.01;
        quieto[2].motion = 0.01;
        quieto[3].motion = 0.01;
        std::vector<Sample> movido = serie({0.30, 0.32, 0.34, 0.36});
        movido[1].motion = 0.60;
        movido[2].motion = 0.60;
        movido[3].motion = 0.60;
        const auto s1 = scoreShotsByMotion(quieto, {});
        const auto s2 = scoreShotsByMotion(movido, {});
        check(s1.size() == 1 && s2.size() == 1, "scoreShotsByMotion: sin cortes hay un plano");
        if (s1.size() == size_t(1) && s2.size() == size_t(1))
            check(s1[0].score > s2[0].score, "scoreShotsByMotion: variedad sin movimiento vale más que movimiento");
    }
    {
        check(scoreShotsByMotion({}, {}).empty(), "scoreShotsByMotion: sin muestras no hay planos");
    }

    // ── El mejor momento ───────────────────────────────────────────────────
    {
        std::vector<Sample> s = serie({0.2, 0.8, 0.2, 0.8});
        s[0].contrast = 0.9; s[1].contrast = 0.1; s[2].contrast = 0.1; s[3].contrast = 0.1;
        const auto b = bestMoment(s, 0.0, 3.0, 1.0);
        near(b.first, 0.0, 1e-9, "bestMoment: el instante con más contraste");
        check(b.second > b.first, "bestMoment: la ventana avanza");
    }
    {
        const auto s = serie({0.2, 0.3});
        const auto b = bestMoment(s, 0.0, 0.0, 1.0);
        near(b.first, 0.0, 1e-9, "bestMoment: una ventana vacía se devuelve tal cual");
    }
    {
        const auto b = bestMoment({}, 0.0, 1.0, 1.0);
        near(b.first, 0.0, 1e-9, "bestMoment: sin muestras devuelve el rango");
    }

    // ── La puntuación de planos con contraste (la ruta vieja) ─────────────
    {
        std::vector<Sample> s = serie({0.2, 0.3, 0.9, 0.8});
        s[0].contrast = 0.5; s[1].contrast = 0.5; s[2].contrast = 0.5; s[3].contrast = 0.5;
        const auto shots = scoreShots(s, {2.0});
        check(shots.size() == size_t(2), "scoreShots: dos planos con un corte");
        if (shots.size() == 2) {
            near(shots[0].end, 2.0, 1e-9, "scoreShots: el plano acaba en el corte");
            near(shots[1].start, 2.0, 1e-9, "scoreShots: el plano nuevo empieza en el corte");
        }
    }

    std::printf("%s: %d comprobaciones, %d fallos\n", g_fail == 0 ? "OK" : "FALLOS", g_checks, g_fail);
    return g_fail == 0 ? 0 : 1;
}
