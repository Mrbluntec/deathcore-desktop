// Deathcore Studio · Pruebas del núcleo puro del Sable de luz (sin GPU).
#include "core/effects/saber.h"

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

double sumAll(const std::vector<float>& v) {
    double s = 0.0;
    for (float f : v) s += f;
    return s;
}

float at(const std::vector<float>& v, uint32_t w, uint32_t x, uint32_t y) {
    return v[size_t(y) * w + x];
}
} // namespace

int main() {
    // ── 1. EL NÚCLEO DE CAJA (RE: ApplySubsampledBoxBlurKernel) ─────────────
    {
        // Un impulso en el centro de una imagen 9x9, con la caja exacta
        // (radio 4, 9 muestras): la energía se conserva y el pico queda en
        // el centro.
        const uint32_t w = 9, h = 9;
        std::vector<float> src(size_t(w) * h, 0.f);
        src[4 * w + 4] = 1.f;
        const std::vector<float> out = saberBoxBlur(src, w, h, 4, 9);

        near(sumAll(out), 1.0, 1e-5, "la caja conserva la energía (suma = 1)");
        near(out[4 * w + 4], 1.0 / 81.0, 1e-6, "el pico queda en el centro (1/81)");

        float peak = 0.f;
        for (float f : out) peak = std::max(peak, f);
        near(peak, out[4 * w + 4], 1e-9, "el centro ES el máximo");

        // El impulso se ha repartido: hay energía lejos del centro.
        check(out[0] > 0.f && out[4 * w + 8] > 0.f, "el impulso se difumina por toda la caja");

        // Una imagen constante no cambia (el kernel está normalizado).
        std::vector<float> flat(size_t(w) * h, 0.37f);
        const std::vector<float> flatOut = saberBoxBlur(flat, w, h, 4, 9);
        bool same = true;
        for (float f : flatOut) same = same && std::fabs(f - 0.37f) < 1e-6;
        check(same, "una imagen constante sale intacta");

        // Un borde: el valor pasa de 1 a 0 por los valores intermedios
        // (la caja difumina el escalón).
        std::vector<float> step(size_t(w) * h, 0.f);
        for (uint32_t y = 0; y < h; ++y)
            for (uint32_t x = 0; x < 4; ++x) step[y * w + x] = 1.f;
        const std::vector<float> stepOut = saberBoxBlur(step, w, h, 2, 5);
        check(at(stepOut, w, 0, 4) > 0.99f, "lejos del borde sigue a 1");
        check(at(stepOut, w, 8, 4) < 0.01f, "lejos del borde sigue a 0");
        const float mid = at(stepOut, w, 3, 4);
        check(mid > 0.05f && mid < 0.95f, "el borde queda difuminado (valor intermedio)");

        // La versión submuestreada (menos muestras que la caja) también
        // conserva el pico en el centro.
        const std::vector<float> sparse = saberBoxBlur(src, w, h, 4, 5);
        near(sumAll(sparse), 1.0, 1e-5, "la caja submuestreada también conserva la energía");
        check(sparse[4 * w + 4] >= sparse[0], "el centro sigue siendo el máximo (submuestreada)");
    }

    // ── 2. LA INTERSECCIÓN DE DOS RECTAS (RE: LineIntersection) ─────────────
    {
        SaberPoint hit{};
        float t = 0.f, u = 0.f;
        // Una horizontal y una vertical que se cruzan.
        const bool ok = saberLineIntersection({0, 0}, {10, 0}, {5, -5}, {5, 5}, &hit, &t, &u);
        check(ok, "dos rectas que se cruzan se cortan");
        near(hit.x, 5.0, 1e-5, "la X del corte es 5");
        near(hit.y, 0.0, 1e-5, "la Y del corte es 0");
        near(t, 0.5, 1e-5, "el parámetro sobre la primera recta es 0,5");
        near(u, 0.5, 1e-5, "el parámetro sobre la segunda recta es 0,5");

        // Paralelas: no hay corte.
        check(!saberLineIntersection({0, 0}, {10, 0}, {0, 5}, {10, 5}, &hit),
              "dos rectas paralelas no se cortan");

        // Dos rectas que se cortan FUERA de los segmentos: la intersección
        // existe (son rectas), pero los parámetros caen fuera de 0..1.
        const bool ok2 = saberLineIntersection({0, 0}, {1, 0}, {5, -5}, {5, 5}, &hit, &t, &u);
        check(ok2, "las rectas se cortan aunque los segmentos no");
        check(t > 1.f || u > 1.f || t < 0.f || u < 0.f,
              "el corte cae fuera de los segmentos (los parámetros salen de 0..1)");

        // Dos segmentos que se cruzan de verdad (un trazo que se cruza a sí
        // mismo): el corte está dentro de los dos.
        check(saberLineIntersection({0, 0}, {10, 10}, {0, 10}, {10, 0}, &hit, &t, &u),
              "los segmentos que se cruzan se cortan");
        check(t >= 0.f && t <= 1.f && u >= 0.f && u <= 1.f,
              "el corte de los segmentos cae dentro de los dos");
        near(hit.x, 5.0, 1e-5, "el cruce de la diagonal está en x = 5");
        near(hit.y, 5.0, 1e-5, "el cruce de la diagonal está en y = 5");
    }

    // ── 3. LOS PUNTOS DEL TRAZO CON LAS ESQUINAS REDONDEADAS ─────────────────
    {
        // Una "L": (0,0) -> (100,0) -> (100,100), sin tangentes (esquinas
        // vivas). La teselación da tres puntos.
        Path path;
        PathVertex a, b, c;
        a.x = 0; a.y = 0;
        b.x = 100; b.y = 0;
        c.x = 100; c.y = 100;
        path.vertices = {a, b, c};

        const std::vector<SaberPoint> sharp = saberBuildPoints(path, 0.f, 8);
        check(sharp.size() == 3, "sin redondeo la polilínea son los tres vértices");
        near(sharp[1].x, 100.0, 1e-4, "el vértice del medio está en x = 100");

        const std::vector<SaberPoint> rounded = saberBuildPoints(path, 10.f, 8);
        check(rounded.size() > sharp.size(), "el redondeo mete los puntos del arco");
        check(rounded.front().x == sharp.front().x && rounded.back().y == sharp.back().y,
              "el redondeo conserva los extremos");

        // Los puntos del arco están a distancia 10 del centro del arco, que
        // para esta esquina (giro de 90 grados) está en (90, 10).
        const float cx = 90.0, cy = 10.0, rad = 10.0;
        int onArc = 0;
        for (const SaberPoint& p : rounded) {
            const float d = std::hypot(p.x - cx, p.y - cy);
            if (std::fabs(d - rad) < 1e-3) ++onArc;
        }
        check(onArc >= 8, "los puntos intermedios están sobre el arco de radio 10");

        // Los extremos del arco tocan los dos tramos (90,0) y (100,10).
        near(rounded[1].x, 90.0, 1e-3, "el arco empieza en (90, 0)");
        near(rounded[1].y, 0.0, 1e-3, "el arco empieza en (90, 0)");
        const SaberPoint& lastArc = rounded[rounded.size() - 2];
        near(lastArc.x, 100.0, 1e-3, "el arco termina en (100, 10)");
        near(lastArc.y, 10.0, 1e-3, "el arco termina en (100, 10)");

        // El recorrido redondeado es más corto que el vivo (los puntos de
        // tangencia se hunden dentro de los tramos).
        auto length = [](const std::vector<SaberPoint>& p) {
            double l = 0.0;
            for (size_t i = 1; i < p.size(); ++i)
                l += std::hypot(double(p[i].x - p[i - 1].x), double(p[i].y - p[i - 1].y));
            return l;
        };
        check(length(rounded) < length(sharp), "el trazo redondeado es más corto que el vivo");

        // La línea no se sale del radio: ningún punto del arco se aleja más
        // de 10 del centro.
        bool inside = true;
        for (size_t i = 1; i + 1 < rounded.size(); ++i) {
            const float d = std::hypot(rounded[i].x - cx, rounded[i].y - cy);
            inside = inside && d <= rad + 1e-3f;
        }
        check(inside, "ningún punto del arco se sale del radio");
    }

    // ── 4. EL RECORTE AL LIENZO (RE: SaberIntersectCanvas) ──────────────────
    {
        const std::vector<SaberPoint> line = {{-50, 50}, {150, 50}};
        const std::vector<SaberPoint> clipped = saberIntersectCanvas(line, 100, 100);
        check(clipped.size() == 2, "el recorte deja los dos extremos del tramo");
        near(clipped.front().x, 0.0, 1e-4, "el recorte empieza en x = 0");
        near(clipped.back().x, 100.0, 1e-4, "el recorte acaba en x = 100");
        near(clipped.front().y, 50.0, 1e-4, "el recorte conserva la Y");

        // Un tramo completamente fuera se desaparece.
        const std::vector<SaberPoint> outside = {{-50, -50}, {-10, -10}};
        check(saberIntersectCanvas(outside, 100, 100).empty(), "lo que está fuera desaparece");
    }

    // ── 5. LA DILATACIÓN (el trazo engordado) ───────────────────────────────
    {
        const uint32_t w = 9, h = 9;
        std::vector<float> src(size_t(w) * h, 0.f);
        for (uint32_t y = 0; y < h; ++y) src[y * w + 4] = 1.f;  // una línea vertical
        const std::vector<float> out = saberDilate(src, w, h, 2);
        for (uint32_t y = 0; y < h; ++y) {
            check(at(out, w, 2, y) > 0.5f, "la dilatación engorda a la izquierda");
            check(at(out, w, 6, y) > 0.5f, "la dilatación engorda a la derecha");
            check(at(out, w, 1, y) < 0.5f, "la dilatación no llega tan lejos");
            check(at(out, w, 7, y) < 0.5f, "la dilatación no llega tan lejos");
        }
        check(at(out, w, 4, 4) > 0.5f, "la línea original sigue dentro");
    }

    // ── 6. LA CURVA DE CALOR ────────────────────────────────────────────────
    {
        float cold[3], hot[3], mid[3];
        saberHeatColor(0.f, cold);
        saberHeatColor(0.5f, mid);
        saberHeatColor(1.f, hot);
        check(cold[0] > cold[1] && cold[1] >= cold[2], "el calor frío es rojo");
        check(hot[0] > 0.9f && hot[1] > 0.9f && hot[2] > 0.6f, "el calor vivo es blanco");
        check(mid[0] >= cold[0] && mid[0] <= hot[0], "el rojo del calor crece con la temperatura");
    }

    // ── 7. EL PERFIL DE LA HOJA ─────────────────────────────────────────────
    {
        LightSaberParams p{};
        HeatParams h{};
        h.amount = 1.f;
        h.center = 0.5f;
        h.spread = 0.5f;

        // En el borde de la hoja (valor 0,5) el calor está en su máximo.
        const SaberSample edge = saberBladeProfile(0.f, 0.5f, 1.f, 1.f, p, h);
        check(edge.heat > 0.9f, "en el borde de la hoja el calor arde");
        // En el cuerpo de la hoja (valor 1) el calor está apagado.
        const SaberSample body = saberBladeProfile(0.f, 1.f, 1.f, 1.f, p, h);
        check(body.heat < 0.2f, "en el cuerpo de la hoja el calor es frío");
        // Sin calor, la hoja es blanca (el calor vale 1).
        HeatParams none{};
        const SaberSample plain = saberBladeProfile(0.f, 1.f, 1.f, 1.f, p, none);
        near(plain.heat, 1.0, 1e-5, "sin calor la hoja es blanca");
        // La hoja siempre cubre al menos el núcleo (la tinta del trazo).
        const SaberSample coreOnly = saberBladeProfile(1.f, 0.f, 1.f, 1.f, p, h);
        check(coreOnly.blade > 0.9f, "el núcleo (la tinta) siempre está cubierto");
        // El filo se inclina hacia el lado pedido.
        const SaberSample right = saberBladeProfile(0.f, 1.f, 1.f, 1.f, p, h);
        const SaberSample left = saberBladeProfile(0.f, 1.f, -1.f, -1.f, p, h);
        check(right.blade > left.blade, "el filo se inclina hacia el lado pedido");
    }

    // ── 8. LOS RADIOS ───────────────────────────────────────────────────────
    {
        LightSaberParams p{};
        p.glowSize = 0.4f;
        p.glowSpread = 0.5f;
        const float r = saberBladeRadius(p);
        check(r >= 2.f && r <= 32.f, "el radio de la hoja está en su rango");
        check(saberGlowRadius(p) > r, "el resplandor llega más lejos que la hoja");
        p.glowSize = 0.f;
        near(saberBladeRadius(p), 2.0, 1e-5, "sin tamaño la hoja es mínima");
    }

    std::printf("saber: %d comprobaciones, %d fallos\n", g_checks, g_fail);
    return g_fail == 0 ? 0 : 1;
}
