// Deathcore Studio · La simulación de partículas (fase 6, primera rebanada).
//
// Es la pieza donde un error silencioso cuesta caro: la simulación es
// FUNCIÓN PURA del instante (scrub y reproducción deben coincidir al
// píxel), así que aquí se comprueba que lo sea, y que la balística cerrada
// diga lo mismo que la integración paso a paso que reemplaza.
//
// Lo que se comprueba:
//   · determinismo: mismo (t, parámetros) → mismo estado, bit a bit;
//   · la balística cerrada contra la integración numérica (paso chico);
//   · la vida: nace en i/rate, muere cuando su edad pasa su vida;
//   · el tope de partículas y el rastrillado;
//   · bordes: t=0, t negativo, cap 0, parámetros degenerados.
#include "core/effects/particles.h"
#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>

using namespace dcore;
using dcore::particles::Params;
using dcore::particles::Particle;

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
    // ── Determinismo: bit a bit ────────────────────────────────────────────
    {
        Params p;
        std::vector<Particle> a(Params{}.maxCount), b(Params{}.maxCount);
        size_t na = particles::simulate(p, 2.5, a.data(), a.size());
        size_t nb = particles::simulate(p, 2.5, b.data(), b.size());
        check(na == nb && na > 0, "misma t y parámetros → misma cantidad viva");
        bool same = na == nb && std::memcmp(a.data(), b.data(), na * sizeof(Particle)) == 0;
        check(same, "misma t y parámetros → estado bit a bit idéntico");
        // Otra semilla → otro cielo (casi seguro distinto; con tope chico no
        // se puede garantizar al 100 %, así que se compara la primera).
        Params q = p; q.seed = 99;
        std::vector<Particle> c(q.maxCount);
        particles::simulate(q, 2.5, c.data(), c.size());
        check(std::memcmp(a.data(), c.data(), sizeof(Particle)) != 0,
              "semilla distinta → estado distinto");
    }

    // ── Balística cerrada contra la integración numérica ───────────────────
    {
        // Sin rozamiento: x(t) = x0 + v0·t + g·t²/2. Se compara contra la
        // integración de Euler con paso 1/1000 s.
        Params p;
        p.rate = 10.f; p.life = 3.f; p.lifeVar = 0.f; p.speedVar = 0.f; p.spread = 0.f;
        p.gravity = 200.f; p.drag = 0.f; p.turbulence = 0.f; p.jitter = 0.f;
        p.angle = -90.f; p.speed = 100.f; p.seed = 7; p.width = p.height = 1000;
        p.emitX = p.emitY = 0.5f;   // emisor en (500, 500)
        const double t = 1.0;
        std::vector<Particle> out(16);
        const size_t n = particles::simulate(p, t, out.data(), out.size());
        check(n == 11, "a 10/s en t=1: nacieron 11 (0..10, la de edad 0 cuenta)");
        // La nacida en t=0 (la más vieja del set): edad exactamente 1 s.
        Particle old = out[0];
        // Euler: dt=0.001, v += g*dt; x += v*dt.
        double y = 500.0, vy = -100.0; // ángulo -90° = hacia arriba
        for (int s = 0; s < 1000; ++s) { vy += 200.0 * 0.001; y += vy * 0.001; }
        near(old.x, 500.0, 1e-4, "sin gravedad horizontal, x no se mueve");
        near(old.y, y, 0.5, "balística cerrada = integración (sin drag)");
        near(old.age01, 1.0 / 3.0, 1e-3, "edad de la nacida en t=0 es 1 s de 3");
        // Con ángulo -90 (arriba): la RECIÉN NACIDA (última del set, edad 0)
        // apunta hacia arriba; la vieja ya cayó y sube (vy = v0 + g·t = +100).
        check(out[n - 1].vy < 0.f, "ángulo -90° = hacia arriba (vy de la recién nacida negativa)");
        near(out[n - 1].vy, -100.0, 1e-4, "velocidad inicial exacta en la recién nacida");
    }
    {
        // Con rozamiento: v(t) → velocidad terminal g/k. La comparación es
        // contra integración analítica propia de la velocidad.
        Params p;
        p.rate = 1.f; p.life = 10.f; p.lifeVar = 0.f; p.speed = 0.f;
        p.gravity = 100.f; p.drag = 2.f;
        p.turbulence = 0.f; p.jitter = 0.f; p.seed = 3; p.width = p.height = 1000;
        p.emitX = p.emitY = 0.5f;
        std::vector<Particle> out(4);
        particles::simulate(p, 2.0, out.data(), out.size());
        // y(t) = y0 + (g/k)(t - (1-e^{-kt})/k)
        const double k = 2.0, g = 100.0, t = 2.0;
        const double yWant = 500.0 + (g / k) * (t - (1.0 - std::exp(-k * t)) / k);
        near(out[0].y, yWant, 1e-3, "balística con drag = fórmula cerrada");
        // La velocidad tiende a g/k = 50 px/s: la mostrada es v0·e^{-kt}+g/k·(1-e^{-kt}).
        const double vyWant = (g / k) * (1.0 - std::exp(-k * t));
        near(out[0].vy, vyWant, 1e-3, "velocidad con drag → terminal g/k");
    }

    // ── La vida: nace en i/rate, muere a su vida ───────────────────────────
    {
        Params p;
        p.rate = 4.f; p.life = 1.f; p.lifeVar = 0.f; // vida fija: todas 1 s
        p.seed = 5; p.width = p.height = 100; p.emitX = p.emitY = 0.f;
        p.speed = 0.f; p.gravity = 0.f; p.turbulence = 0.f; p.jitter = 0.f;
        check(particles::countAlive(p, 0.5) == 3, "t=0.5 con rate 4: nacieron 3 (0,1,2), todas vivas");
        check(particles::countAlive(p, 1.0) == 5, "t=1.0: nacieron 5, ninguna muerta (edad 1 no supera vida 1)");
        check(particles::countAlive(p, 1.249) == 4, "t=1.249: la 0.ª murió (edad 1.249 > 1.0), viven 4");
        check(particles::countAlive(p, 2.5) == 5, "t=2.5: nacieron 10, vivas las de i=6..10");
        std::vector<Particle> out(8);
        const size_t n = particles::simulate(p, 0.25, out.data(), out.size());
        check(n == 2, "en t=0.25 viven la nacida en t=0 y la de edad 0");
        near(out[0].age01, 0.25, 1e-5, "edad 0.25 s de vida 1 s");
    }

    // ── Tope y rastrillado ─────────────────────────────────────────────────
    {
        Params p;
        p.rate = 1000.f; p.life = 2.f; p.lifeVar = 0.f; p.maxCount = 100; p.seed = 11;
        // Rango 0..1000 = 1001 nacimientos > tope → stride 11 → 91 vivas.
        check(particles::countAlive(p, 1.0) == 91, "el rastrillado ajusta el conteo (stride 11 sobre 1001)");
        std::vector<Particle> out(1000);
        const size_t n = particles::simulate(p, 1.0, out.data(), out.size());
        check(n == 91, "simulate respeta el mismo rastrillado");
        // El stride conserva el índice 0: la más vieja del cielo.
        check(out[0].age01 >= 0.34f, "el rastrillado conserva la más vieja (i=0)");
        // Consistencia con vida variable también.
        p.lifeVar = 0.4f;
        std::vector<Particle> big(4000);
        const size_t nb = particles::simulate(p, 1.0, big.data(), big.size());
        check(nb == particles::countAlive(p, 1.0), "simulate y countAlive coinciden (vida variable)");
    }

    // ── Turbulencia: desplazamiento acotado, no fuerza ─────────────────────
    {
        Params p;
        p.rate = 1.f; p.life = 4.f; p.lifeVar = 0.f; p.speed = 0.f;
        p.gravity = 0.f; p.drag = 0.f;
        p.turbulence = 50.f; p.jitter = 0.f; p.seed = 42; p.width = p.height = 1000;
        p.emitX = p.emitY = 0.5f;
        std::vector<Particle> a(4), b(4);
        particles::simulate(p, 1.0, a.data(), a.size());
        particles::simulate(p, 2.0, b.data(), b.size());
        // Nació en t=0, vida 4: en t=1 la amplitud es 50·(1-1/4)=37.5 px.
        const double dx = std::hypot(a[0].x - 500.0, a[0].y - 500.0);
        check(dx <= 38.0, "turbulencia acotada por amplitud·fade (t=1)");
        const double dx2 = std::hypot(b[0].x - 500.0, b[0].y - 500.0);
        check(dx2 <= 26.0, "turbulencia decae hacia la muerte (t=2, fade 0.5)");
        // Y a la muerte exacta vuelve al emisor (fade 0).
        std::vector<Particle> c(4);
        particles::simulate(p, 3.999, c.data(), c.size());
        const double dx3 = std::hypot(c[0].x - 500.0, c[0].y - 500.0);
        check(dx3 < 0.5, "en la muerte la turbulencia es 0 (vuelve al emisor)");
    }

    // ── Bordes ─────────────────────────────────────────────────────────────
    {
        Params p;
        std::vector<Particle> out(8);
        check(particles::simulate(p, 0.0, out.data(), out.size()) == 0, "t=0: nada vivo");
        check(particles::simulate(p, -1.0, out.data(), out.size()) == 0, "t negativo: nada vivo");
        check(particles::simulate(p, 1.0, nullptr, 4) == 0, "out nulo: 0");
        check(particles::simulate(p, 1.0, out.data(), 0) == 0, "cap 0: 0");
        Params deg; deg.rate = 0.f; deg.life = 0.f;   // parámetros degenerados
        check(particles::simulate(deg, 1.0, out.data(), out.size()) == 0,
              "rate y vida 0: nada (no divide por cero)");
        Params one; one.rate = 1.f; one.life = 0.04f; // vida mínima respetada
        check(particles::countAlive(one, 0.02) >= 1, "vida acotada abajo (0.05 s): sigue viva al nacer");
    }

    // ── Coordenadas de nacimiento (herencia de color) ─────────────────────
    {
        static_assert(sizeof(Particle) == 48, "Particle debe mantener 48 B para std140");
        Params p;
        p.rate = 1.f; p.life = 5.f; p.lifeVar = 0.f; p.speed = 180.f; p.speedVar = 0.f;
        p.angle = -45.f; p.spread = 0.f; p.gravity = 300.f; p.drag = 0.5f;
        p.turbulence = 40.f; p.jitter = 12.f; p.seed = 21;
        p.width = 1000.f; p.height = 800.f; p.emitX = 0.3f; p.emitY = 0.4f;
        const float ex = 300.f, ey = 320.f;

        std::vector<Particle> tEarly(4), tLate(4);
        check(particles::simulate(p, 0.25, tEarly.data(), tEarly.size()) == 1, "t=0.25: 1 partícula viva");
        check(particles::simulate(p, 2.50, tLate.data(), tLate.size()) >= 1, "t=2.50: la primera sigue viva");
        const Particle& a = tEarly[0];
        const Particle& b = tLate[0];
        check(std::fabs(a.birthX - ex) <= p.jitter + 1e-4f && std::fabs(a.birthY - ey) <= p.jitter + 1e-4f,
              "birthX/Y dentro de emit ± jitter");
        near(a.birthX, b.birthX, 1e-6, "birthX se mantiene constante durante la vida");
        near(a.birthY, b.birthY, 1e-6, "birthY se mantiene constante durante la vida");
        check(std::hypot(b.x - b.birthX, b.y - b.birthY) > 10.f,
              "x/y se desplazan mientras birthX/Y permanecen en el nacimiento");
    }

    if (g_fail == 0) std::printf("partículas: %d comprobaciones ✓\n", g_checks);
    else std::printf("partículas: %d de %d comprobaciones FALLARON\n", g_fail, g_checks);
    return g_fail == 0 ? 0 : 1;
}
