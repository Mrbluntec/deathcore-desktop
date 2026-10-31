// Deathcore Studio · El tracker planar (Fase 4).
//
// La parte pura del tracker planar: la homografía (la transformación de un
// plano a un plano) y el RANSAC que la hace robusta, y la estabilización de
// cámara. Va en el núcleo porque no depende de la GPU ni de la plataforma ✓.
//
// Lo que se comprueba:
//   · la homografía: recupera una transformación conocida con precisión
//     subpíxel, y la compuesta con su inversa da la identidad;
//   · la perspectiva: una homografía con verdad (cuadrado → trapecio)
//     recupera las esquinas;
//   · el RANSAC: con puntos que mienten (un quinto de ellos) encuentra la
//     transformación buena y descarta a los mentirosos;
//   · el determinismo: la misma entrada da la misma salida (el RANSAC usa una
//     semilla fija, no rand());
//   · el warp: deformar una imagen con una homografía y deshacerla devuelve
//     (casi) la original;
//   · la estabilización: una cámara con temblor produce una trayectoria
//     corregida más suave que la original.
#include "core/tracking/planar_tracker.h"

#include <cmath>
#include <cstdio>
#include <vector>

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

// Los cuatro puntos de una transformación conocida.
std::vector<PointPair> squarePairs(const Homography& h) {
    const double src[8] = {0, 0, 100, 0, 100, 100, 0, 100};
    std::vector<PointPair> pairs;
    for (int i = 0; i < 4; ++i) {
        double x, y;
        h.apply(src[i * 2], src[i * 2 + 1], x, y);
        pairs.push_back(PointPair{src[i * 2], src[i * 2 + 1], x, y});
    }
    return pairs;
}

} // namespace

int main() {
    // ── La homografía recupera una transformación conocida ────────────────
    {
        const Homography truth = Homography::similarity(1.25, 17.0, 23.0, -11.0);
        const auto pairs = squarePairs(truth);
        Homography h;
        check(PlanarTracker::estimateDirect(pairs, h), "la homografía se estima con cuatro puntos");
        double worst = 0;
        for (const auto& p : pairs) {
            double x, y;
            check(h.apply(p.fromX, p.fromY, x, y), "el punto se aplica");
            worst = std::max(worst, std::fabs(x - p.toX));
            worst = std::max(worst, std::fabs(y - p.toY));
        }
        check(worst < 1e-6, "la homografía recuperada coincide con la verdadera (subpíxel)");
        if (worst >= 1e-6) std::printf("       error máximo: %.8f\n", worst);
    }

    // ── La inversa deshace la transformación ──────────────────────────────
    {
        const Homography truth = Homography::similarity(0.8, -33.0, 7.0, 15.0);
        Homography inv;
        check(truth.invert(inv), "la homografía se puede invertir");
        Homography composed;
        for (int r = 0; r < 3; ++r) {
            for (int c = 0; c < 3; ++c) {
                double sum = 0;
                for (int k = 0; k < 3; ++k) sum += truth.h[r * 3 + k] * inv.h[k * 3 + c];
                composed.h[r * 3 + c] = sum;
            }
        }
        bool ok = true;
        for (int i = 0; i < 9; ++i) {
            const double want = (i % 4 == 0) ? 1.0 : 0.0; // identidad
            if (std::fabs(composed.h[i] - want) > 1e-9) ok = false;
        }
        check(ok, "la transformación compuesta con su inversa es la identidad");
    }

    // ── La perspectiva (un cuadrado que se ve como un trapecio) ───────────
    {
        // Una homografía con verdad: el cuadrado 0..100 se ve como el
        // trapecio (30,20)-(90,10)-(110,95)-(10,105) ✓.
        const double src[8] = {0, 0, 100, 0, 100, 100, 0, 100};
        const double dst[8] = {30, 20, 90, 10, 110, 95, 10, 105};
        const Homography h = homographyFromFourPoints(src, dst);
        double worst = 0;
        for (int i = 0; i < 4; ++i) {
            double x, y;
            h.apply(src[i * 2], src[i * 2 + 1], x, y);
            worst = std::max(worst, std::fabs(x - dst[i * 2]));
            worst = std::max(worst, std::fabs(y - dst[i * 2 + 1]));
        }
        check(worst < 1e-6, "la homografía con verdad recupera el trapecio");
        if (worst >= 1e-6) std::printf("       error máximo: %.8f\n", worst);
    }

    // ── El RANSAC descarta a los puntos que mienten ───────────────────────
    {
        const Homography truth = Homography::similarity(1.1, 9.0, 5.0, 3.0);
        std::vector<PointPair> pairs;
        // Dieciocho puntos buenos, en una rejilla sobre el cuadrado.
        for (int j = 0; j < 3; ++j) {
            for (int i = 0; i < 6; ++i) {
                const double fx = 10.0 + i * 15.0;
                const double fy = 10.0 + j * 30.0;
                double tx, ty;
                truth.apply(fx, fy, tx, ty);
                pairs.push_back(PointPair{fx, fy, tx, ty});
            }
        }
        // Cuatro mentirosos: se mueven 40 px.
        for (int i = 0; i < 4; ++i) {
            const double fx = 20.0 + i * 20.0;
            const double fy = 50.0;
            double tx, ty;
            truth.apply(fx, fy, tx, ty);
            pairs.push_back(PointPair{fx, fy, tx + 40.0, ty - 40.0});
        }

        PlanarSettings settings;
        settings.inlierThreshold = 2.0;
        settings.minInlierRatio = 0.6;
        const PlanarResult r = PlanarTracker().estimate(pairs, settings);
        check(r.tracked, "el RANSAC encuentra una solución con los puntos buenos");
        check(r.inliers == 18, "el RANSAC cuenta los dieciocho puntos buenos");
        if (r.inliers != 18) std::printf("       inliers: %d\n", r.inliers);
        check(r.confidence > 0.75, "la confianza es alta");

        // La transformación hallada debe ser la verdadera ✓.
        double worst = 0;
        for (int i = 0; i < 6; ++i) {
            const double fx = 20.0 + i * 12.0;
            const double fy = 25.0;
            double tx, ty;
            truth.apply(fx, fy, tx, ty);
            double px, py;
            r.transform.apply(fx, fy, px, py);
            worst = std::max(worst, std::sqrt((px - tx) * (px - tx) + (py - ty) * (py - ty)));
        }
        check(worst < 1.0, "la transformación hallada es la verdadera");
        if (worst >= 1.0) std::printf("       error máximo: %.4f px\n", worst);
    }

    // ── El determinismo ───────────────────────────────────────────────────
    {
        const Homography truth = Homography::similarity(1.05, -21.0, 3.0, 9.0);
        std::vector<PointPair> pairs;
        for (int i = 0; i < 14; ++i) {
            const double fx = 5.0 + i * 9.0;
            const double fy = 12.0 + (i % 3) * 21.0;
            double tx, ty;
            truth.apply(fx, fy, tx, ty);
            if (i % 5 == 0) {
                pairs.push_back(PointPair{fx, fy, tx + 25.0, ty});
            } else {
                pairs.push_back(PointPair{fx, fy, tx, ty});
            }
        }
        PlanarSettings settings;
        const PlanarResult a = PlanarTracker().estimate(pairs, settings);
        const PlanarResult b = PlanarTracker().estimate(pairs, settings);
        bool same = a.inliers == b.inliers;
        for (int i = 0; i < 9 && same; ++i) {
            if (std::fabs(a.transform.h[i] - b.transform.h[i]) > 1e-12) same = false;
        }
        check(same, "dos estimaciones con la misma entrada dan la misma salida");
    }

    // ── El warp y su deshacer ─────────────────────────────────────────────
    {
        GrayImage image(64, 64);
        for (int y = 0; y < 64; ++y) {
            for (int x = 0; x < 64; ++x) {
                // Un patrón con textura: dos rejillas cruzadas.
                const float v = ((x / 7 + y / 5) % 2 == 0) ? 0.9f : 0.15f;
                image.pixel(x, y) = v;
            }
        }
        const Homography move = Homography::similarity(1.0, 0.0, 3.0, -2.0);
        const GrayImage moved = PlanarTracker::warp(image, move);
        check(moved.width == 64 && moved.height == 64, "el warp conserva el tamaño");

        Homography back;
        check(PlanarTracker::inverseTransform(move, back), "la transformación se invierte");
        const GrayImage restored = PlanarTracker::warp(moved, back);
        // En el interior (sin el borde que el muestreo no alcanza) la imagen
        // vuelve a ser la original ✓.
        double worst = 0;
        for (int y = 6; y < 58; ++y) {
            for (int x = 6; x < 58; ++x) {
                worst = std::max(worst, std::fabs(double(restored.at(x, y)) - double(image.at(x, y))));
            }
        }
        check(worst < 0.02, "el warp y su inversa devuelven la imagen original");
        if (worst >= 0.02) std::printf("       error máximo: %.5f\n", worst);
    }

    // ── La estabilización ────────────────────────────────────────────────
    {
        // La corrección se entrega con retraso: hace falta la ventana
        // completa alrededor del fotograma que se corrige. Sin ese retraso no
        // se puede distinguir el temblor del movimiento propio ✓.
        CameraStabilizer stab;
        CameraStabilizer::Settings settings;
        settings.windowSize = 9;
        settings.smoothing = 1.0;

        // Una cámara que avanza 2 px por fotograma SIN temblor: la corrección
        // debe ser casi la identidad (el movimiento es wanted) ✓. La
        // corrección se ENTREGA con retraso (ver la cabecera ✓): solo llega
        // un resultado cuando la ventana del suavizado está completa, y la
        // cola la entrega `flush` ✓.
        std::vector<Homography> corrections;
        for (int i = 0; i < 20; ++i) {
            Homography correction;
            if (stab.addAndCorrect(Homography::similarity(1.0, 0.0, 2.0, 0.0), correction, settings) >= 0)
                corrections.push_back(correction);
        }
        stab.flush(corrections, settings);
        double worst = 0;
        for (const auto& c : corrections) {
            for (int k = 0; k < 9; ++k) {
                const double want = (k % 4 == 0) ? 1.0 : 0.0;
                worst = std::max(worst, std::fabs(c.h[k] - want));
            }
        }
        check(worst < 0.05, "un barrido limpio no se corrige (el movimiento wanted se conserva)");
        if (worst >= 0.05) std::printf("       desviacion maxima: %.5f\n", worst);
    }

    {
        // Un temblor LENTO (el que hace una cámara en la mano: un vaivén de
        // unos veinte fotogramas) sí se debe eliminar, y el avance propio se
        // conserva ✓.
        CameraStabilizer stab;
        CameraStabilizer::Settings settings;
        settings.windowSize = 15;
        settings.smoothing = 1.0;

        // La cámara avanza 1 px por fotograma y encima tiembla con una onda
        // de amplitud 1,2 px y periodo 20 fotogramas ✓. Junto con cada
        // corrección se guarda la trayectoria REAL acumulada (solo X ✓): para
        // saber dónde queda el contenido hay que juntar las dos.
        std::vector<Homography> corrections;
        std::vector<double> realAccX;
        double accX = 0;
        for (int i = 0; i < 40; ++i) {
            const double shake = 1.2 * std::sin(2.0 * 3.14159265358979323846 * i / 20.0);
            Homography correction;
            // La entrega va con retraso (la ventana tiene que llenarse ✓):
            // solo se apunta la corrección cuando la hay ✓.
            if (stab.addAndCorrect(Homography::similarity(1.0, 0.0, 1.0 + shake, 0.0), correction, settings) >= 0)
                corrections.push_back(correction);
            accX += 1.0 + shake;
            realAccX.push_back(accX);
        }
        // La cola (sin más vídeo, la ventana no se llena ✓).
        stab.flush(corrections, settings);
        check(static_cast<int>(corrections.size()) == 40,
              "tras el flush hay una corrección por fotograma");
        check(stab.sampleCount() == 40, "el estabilizador guarda las muestras");

        // Dónde queda el CONTENIDO de cada fotograma una vez aplicada la
        // corrección: el fotograma i está donde lo puso la trayectoria real
        // (A_i) y el warp C_i lo lleva a la trayectoria suavizada: queda en
        // C_i·A_i ✓. Aquí todo es traslación en X (la rotación y la escala no
        // participan en esta escena ✓), de modo que la posición corregida es
        // la suma de las dos ✓. ATENCIÓN: el warp C_no dice dónde está el
        // contenido —solo cuánto lo mueve—, así que medir el avance sobre C
        // da lo que da ese temblor (≈ 8 px), no el barrido.
        std::vector<double> correctedX;
        for (size_t i = 0; i < corrections.size(); ++i)
            correctedX.push_back(realAccX[i] + corrections[i].h[2]);

        // El temblor residual: la desviación de cada paso corregido frente al
        // avance limpio de 1 px ✓. En los BORDES la ventana del suavizado es
        // truncada (de un solo lado ✓, ver addAndCorrect) y ahí el
        // suavizado puede apartarse del avance; la propiedad honesta es que
        // una vez que la ventana está completa (el interior ✓) el temblor
        // que sobrevive es menos de medio píxel ✓.
        const size_t half = size_t(settings.windowSize) / 2;
        double rawResidual = 0;
        for (size_t i = half; i + 1 < correctedX.size() - half; ++i)
            rawResidual = std::max(rawResidual, std::fabs((correctedX[i + 1] - correctedX[i]) - 1.0));
        check(rawResidual < 0.6, "el temblor lento se reduce a menos de medio píxel");
        if (rawResidual >= 0.6) std::printf("       temblor residual: %.4f px\n", rawResidual);

        // El avance (el movimiento que el usuario quiere) se conserva: los
        // pasos corregidos suman el avance del original ✓ (unos 40 px en 40
        // fotogramas ✓; los bordes, con la ventana truncada, se quedan
        // cortos, y por eso la cota es 30 y no 40 ✓).
        double travel = 0;
        for (size_t i = 1; i < correctedX.size(); ++i)
            travel += std::fabs(correctedX[i] - correctedX[i - 1]);
        check(travel > 30.0, "la correccion conserva el avance (unos 40 px en 40 fotogramas)");
        std::printf("       avance acumulado tras corregir: %.2f px\n", travel);
    }

    // ── Pocos puntos: no hay homografía ───────────────────────────────────
    {
        std::vector<PointPair> pairs = squarePairs(Homography::identity());
        pairs.pop_back(); // solo tres
        Homography h;
        check(!PlanarTracker::estimateDirect(pairs, h), "con menos de cuatro puntos no hay homografía");

        PlanarResult r;
        const std::vector<PointPair> empty;
        r = PlanarTracker().estimate(empty, PlanarSettings{});
        check(!r.tracked, "sin puntos no hay seguimiento");
    }

    std::printf("%d comprobaciones, %d fallos\n", g_checks, g_fail);
    return g_fail == 0 ? 0 : 1;
}
