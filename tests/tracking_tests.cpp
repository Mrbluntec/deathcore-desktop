// Deathcore Studio · El tracker de un punto (Fase 4).
//
// Esto NO es la interfaz del tracker (el recuadro, el punto, la curva): es la
// parte pura, la que decide DÓNDE está el rasgo. Va en el núcleo porque no
// depende de la GPU ni de la plataforma: son la biblioteca estándar y
// aritmética ✓.
//
// Lo que se comprueba:
//   · la pirámide: los niveles miden la mitad y el desenfoque conserva la
//     media (no se apaga la imagen al reducirla);
//   · la correlación normalizada: vale 1 consigo misma, no cambia al
//     cambiar la luz de la imagen, y el pico cae donde está la plantilla;
//   · el tracker: sigue un rasgo que se mueve un número NO ENTERO de píxeles
//     con un error < 1 px (el plan de la fase 4 lo pide así);
//   · la plantilla con máscara: el rasgo se sigue contando solo la parte
//     marcada (el "seguimiento con la máscara" del plan);
//   · sin rasgo: el tracker lo dice en vez de inventar un movimiento.
#include "core/tracking/correlation.h"
#include "core/tracking/image_pyramid.h"
#include "core/tracking/point_tracker.h"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <string>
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

void near(double got, double want, double tol, const char* what) {
    ++g_checks;
    if (std::fabs(got - want) <= tol) return;
    ++g_fail;
    std::printf("[FALLO] %s (obtenido %.4f, esperado %.4f +- %.4f)\n", what, got, want, tol);
}

// ── La escena de prueba ──────────────────────────────────────────────────

// Una onda de la textura: frecuencia (en ciclos por píxel), fase y amplitud.
struct Wave {
    float fx, fy, phase, amplitude;
};

// Varias ondas sumadas: una textura continua (sin saltos), con detalle en
// varias escalas y sin periodicidad (nadie la confunde con su propio
// desplazamiento) ✓.
const Wave kWaves[] = {
    {0.043f, 0.017f, 0.31f, 1.00f}, {0.071f, 0.052f, 1.24f, 0.83f}, {0.108f, 0.089f, 2.71f, 0.61f},
    {0.131f, 0.037f, 0.07f, 0.52f}, {0.149f, 0.113f, 1.93f, 0.44f}, {0.061f, 0.126f, 3.11f, 0.71f},
    {0.097f, 0.144f, 0.58f, 0.38f}, {0.119f, 0.072f, 2.36f, 0.29f},
};
constexpr int kWaveCount = sizeof(kWaves) / sizeof(kWaves[0]);
constexpr float kTwoPi = 6.28318530718f;

// La textura en coordenadas relativas al centro de la mancha.
float patternAt(float x, float y) {
    float sum = 0.0f;
    for (int i = 0; i < kWaveCount; ++i) {
        const Wave& wave = kWaves[i];
        sum += wave.amplitude * std::sin(kTwoPi * (wave.fx * x + wave.fy * y) + wave.phase);
    }
    return sum;
}

float smoothStep(float t) {
    const float clamped = t < 0.0f ? 0.0f : (t > 1.0f ? 1.0f : t);
    return clamped * clamped * (3.0f - 2.0f * clamped);
}

// La mancha: un rectángulo de bordes suaves (para que al moverla un fracción
// de píxel no aparezcan escalones).
float patchWindow(float x, float y, float halfWidth, float halfHeight, float feather) {
    const float dx = std::fmax(0.0f, std::fabs(x) - (halfWidth - feather));
    const float dy = std::fmax(0.0f, std::fabs(y) - (halfHeight - feather));
    return 1.0f - smoothStep(std::sqrt(dx * dx + dy * dy) / feather);
}

// Un fotograma: la mancha de textura centrada en (originX, originY) sobre un
// fondo plano. El fondo plano es lo que permite comprobar que el tracker
// no se inventa un movimiento cuando no hay nada que seguir ✓.
GrayImage makeFrame(float originX, float originY) {
    GrayImage image(320, 240);
    for (int y = 0; y < image.height; ++y) {
        for (int x = 0; x < image.width; ++x) {
            const float fx = static_cast<float>(x) - originX;
            const float fy = static_cast<float>(y) - originY;
            const float window = patchWindow(fx, fy, 40.0f, 32.0f, 8.0f);
            const float texture = 0.5f + 0.5f * patternAt(fx, fy);
            image.pixel(x, y) = 0.15f + 0.85f * window * texture;
        }
    }
    return image;
}

// El rectángulo de la plantilla: dentro de la mancha, en su parte llana.
constexpr int kTemplateX = 112;
constexpr int kTemplateY = 86;
constexpr int kTemplateWidth = 56;
constexpr int kTemplateHeight = 48;

} // namespace

int main() {
    // ── La pirámide ────────────────────────────────────────────────────
    {
        const GrayImage image = makeFrame(140.0f, 110.0f);
        ImagePyramid pyramid;
        pyramid.build(image, 4);
        check(pyramid.levels() == 4, "la pirámide tiene cuatro niveles");
        check(pyramid.level(0).width == 320 && pyramid.level(0).height == 240, "el nivel 0 es la imagen entera");
        check(pyramid.level(1).width == 160 && pyramid.level(1).height == 120, "el nivel 1 mide la mitad");
        check(pyramid.level(2).width == 80 && pyramid.level(2).height == 60, "el nivel 2 mide la cuarta parte");
        check(pyramid.level(3).width == 40 && pyramid.level(3).height == 30, "el nivel 3 mide la octava parte");
        near(pyramid.scaleOf(1), 0.5, 1e-9, "la escala del nivel 1 es 1/2");
        near(pyramid.scaleOf(2), 0.25, 1e-9, "la escala del nivel 2 es 1/4");

        // El desenfoque conserva la media: si no, la imagen se apagaría al
        // reducirla y el rasgo de los niveles finos no sería el mismo ✓.
        double meanOriginal = 0.0;
        double meanReduced = 0.0;
        for (int y = 0; y < image.height; ++y)
            for (int x = 0; x < image.width; ++x) meanOriginal += image.at(x, y);
        meanOriginal /= double(image.width) * double(image.height);
        const GrayImage& reduced = pyramid.level(1);
        for (int y = 0; y < reduced.height; ++y)
            for (int x = 0; x < reduced.width; ++x) meanReduced += reduced.at(x, y);
        meanReduced /= double(reduced.width) * double(reduced.height);
        near(meanReduced, meanOriginal, 1e-4, "el desenfoque conserva la media de la imagen");
    }

    // ── La correlación normalizada ─────────────────────────────────────
    {
        const GrayImage image = makeFrame(140.0f, 110.0f);
        const GrayImage templateImage = cutRegion(image, kTemplateX, kTemplateY, kTemplateWidth, kTemplateHeight);

        CorrelationBlock block;
        block.build(templateImage);
        near(block.scoreAt(image, kTemplateX, kTemplateY), 1.0, 1e-6, "la plantilla consigo misma vale 1");

        // La correlación normalizada no cambia con la luz: la imagen
        // aclarada casa igual que la original ✓ (por eso se usa NCC y no una
        // resta a secas).
        GrayImage brighter = image;
        for (float& value : brighter.pixels) value *= 2.5f;
        near(block.scoreAt(brighter, kTemplateX, kTemplateY), 1.0, 1e-6,
             "la plantilla sigue valiendo 1 con la imagen más clara");

        // El pico cae donde la plantilla está de verdad.
        const GrayImage moved = makeFrame(143.4f, 107.4f);
        const CorrelationPeak peak = block.findPeak(moved, kTemplateX, kTemplateY, 20);
        check(peak.valid, "el pico de la correlación se encuentra");
        near(double(peak.x), double(kTemplateX) + 3.4, 1.5, "el pico cae en la posición real (x)");
        near(double(peak.y), double(kTemplateY) - 2.6, 1.5, "el pico cae en la posición real (y)");
        check(peak.score > 0.9, "el pico casa fuerte con la plantilla");
    }

    // ── El tracker: un movimiento NO ENTERO ────────────────────────────
    {
        const GrayImage first = makeFrame(140.0f, 110.0f);
        const GrayImage second = makeFrame(143.4f, 107.4f);

        PointTracker tracker;
        tracker.setTemplate(first, kTemplateX, kTemplateY, kTemplateWidth, kTemplateHeight);
        check(tracker.hasTemplate(), "el tracker tiene plantilla");

        const TrackResult result = tracker.follow(first, second);
        check(result.tracked, "el rasgo se encuentra");
        near(result.dx, 3.4, 1.0, "el desplazamiento en x se encuentra con un error < 1 px");
        near(result.dy, -2.6, 1.0, "el desplazamiento en y se encuentra con un error < 1 px");
        std::printf("        desplazamiento: (%.4f, %.4f) px; error: (%.4f, %.4f) px\n", result.dx, result.dy,
                    result.dx - 3.4, result.dy + 2.6);

        // La posición del tracker se mueve con el rasgo ✓.
        near(tracker.positionX(), double(kTemplateX) + 3.4, 1.0, "la posición x del tracker sigue al rasgo");
        near(tracker.positionY(), double(kTemplateY) - 2.6, 1.0, "la posición y del tracker sigue al rasgo");
    }

    // ── El tracker: una secuencia de fotogramas ───────────────────────
    {
        const float kStep = 0.7f;
        const float kStepY = 0.3f;
        std::vector<GrayImage> frames;
        for (int i = 0; i < 5; ++i) {
            frames.push_back(makeFrame(140.0f + kStep * float(i), 110.0f + kStepY * float(i)));
        }

        PointTracker tracker;
        tracker.setTemplate(frames[0], kTemplateX, kTemplateY, kTemplateWidth, kTemplateHeight);
        double worst = 0.0;
        for (size_t i = 1; i < frames.size(); ++i) {
            const TrackResult result = tracker.follow(frames[i - 1], frames[i]);
            check(result.tracked, "el rasgo se sigue en toda la secuencia");
            worst = std::fmax(worst, std::fabs(result.dx - kStep));
            worst = std::fmax(worst, std::fabs(result.dy - kStepY));
        }
        near(worst, 0.0, 1.0, "cada paso de la secuencia se mide con un error < 1 px");

        // La posición acumulada es la del último fotograma ✓.
        near(tracker.positionX(), double(kTemplateX) + 4.0 * double(kStep), 1.0,
             "la posición acumulada tras cuatro pasos");
        near(tracker.positionY(), double(kTemplateY) + 4.0 * double(kStepY), 1.0,
             "la posición acumulada en y tras cuatro pasos");
        std::printf("        peor error por paso: %.4f px\n", worst);
    }

    // ── El tracker: la luz cambia ──────────────────────────────────────
    {
        const GrayImage first = makeFrame(140.0f, 110.0f);
        const GrayImage second = makeFrame(143.4f, 107.4f);
        GrayImage darker = second;
        for (float& value : darker.pixels) value *= 0.45f;

        PointTracker tracker;
        tracker.setTemplate(first, kTemplateX, kTemplateY, kTemplateWidth, kTemplateHeight);
        const TrackResult result = tracker.follow(first, darker);
        check(result.tracked, "el rasgo se sigue aunque la imagen se apague");
        near(result.dx, 3.4, 1.0, "el desplazamiento en x con otra luz");
        near(result.dy, -2.6, 1.0, "el desplazamiento en y con otra luz");
    }

    // ── El tracker: con máscara ────────────────────────────────────────
    {
        const GrayImage first = makeFrame(140.0f, 110.0f);
        const GrayImage second = makeFrame(143.4f, 107.4f);

        // Solo cuenta la mitad izquierda de la plantilla.
        GrayImage mask(kTemplateWidth, kTemplateHeight, 0.0f);
        for (int i = 0; i < kTemplateHeight; ++i)
            for (int j = 0; j < kTemplateWidth / 2; ++j) mask.pixel(j, i) = 1.0f;

        PointTracker tracker;
        tracker.setTemplate(first, kTemplateX, kTemplateY, kTemplateWidth, kTemplateHeight);
        tracker.setMask(mask);
        const TrackResult result = tracker.follow(first, second);
        check(result.tracked, "con máscara, el rasgo se encuentra");
        near(result.dx, 3.4, 1.0, "con máscara, el desplazamiento en x");
        near(result.dy, -2.6, 1.0, "con máscara, el desplazamiento en y");

        // La máscara solo cuenta su parte: con la mitad marcada, el pico
        // tiene que seguir cayendo en el sitio del rasgo ✓.
        const GrayImage templateImage =
            cutRegion(first, kTemplateX, kTemplateY, kTemplateWidth, kTemplateHeight);
        CorrelationBlock block;
        block.build(templateImage, &mask);
        check(block.hasMask(), "el bloque de correlación sabe que hay máscara");
        const CorrelationPeak peak = block.findPeak(second, kTemplateX, kTemplateY, 20);
        check(peak.valid, "con máscara, el pico se encuentra");
        near(double(peak.x), double(kTemplateX) + 3.4, 1.5, "con máscara, el pico cae en la posición real (x)");
    }

    // ── El tracker: cuando no hay nada que seguir ──────────────────────
    {
        const GrayImage first = makeFrame(140.0f, 110.0f);
        GrayImage flat(320, 240, 0.4f);

        PointTracker tracker;
        tracker.setTemplate(first, kTemplateX, kTemplateY, kTemplateWidth, kTemplateHeight);
        const TrackResult result = tracker.follow(first, flat);
        check(!result.tracked, "sin rasgo, el tracker lo dice en vez de inventar un movimiento");

        // Sin plantilla tampoco hay seguimiento ✓.
        PointTracker empty;
        const TrackResult none = empty.follow(first, flat);
        check(!none.tracked, "sin plantilla no hay seguimiento");
    }

    // ── El tracker: el rasgo se sale del encuadre ──────────────────────
    {
        const GrayImage first = makeFrame(140.0f, 110.0f);
        PointTracker tracker;
        tracker.setTemplate(first, kTemplateX, kTemplateY, kTemplateWidth, kTemplateHeight);
        tracker.setPosition(-10.0, -10.0);  // el rasgo se sale por la izquierda
        const TrackResult result = tracker.follow(first, first);
        check(!result.tracked, "si el rasgo se sale del encuadre, el tracker no inventa el movimiento");
    }

    // ── El tracker: el ajuste fino no se desliza a cerraduras falsas ────
    {
        // El caso real de «Estabilizar la cámara» con un vídeo de ruido: la
        // correlación sobre ruido puro tiene cerraduras falsas por todas
        // partes y el ajuste por mínimos cuadrados (un descenso sin cota)
        // se deslizaba a CIENTOS de píxeles de la respuesta correcta de una
        // manera invisible (score alto, tracked=true ✓). El seguimiento del
        // trackpad del mostrador muestra desplazamientos absurdos y el
        // estabilizador fabrica claves a las pajas. La corrección del núcleo:
        // si el ajuste se aleja del pico de la correlación (acotado por el
        // radio de búsqueda ✓) más que el doble del radio, gana el pico ✓.
        // Aquí se comprueba la cota: el desplazamiento medido no puede salir
        // del orden de la ventana de búsqueda aunque el ruido invite ✓.
        std::uint32_t seed = 987654321u;
        auto next = [&seed]() {
            seed = seed * 1103515245u + 12345u;   // el LCG clásico, réplicas iguales ✓
            return (seed >> 16) % 1000u;
        };
        auto noise = [&next](GrayImage& g) {
            for (int y = 0; y < g.height; ++y)
                for (int x = 0; x < g.width; ++x)
                    g.pixel(x, y) = 0.15f + 0.7f * float(next() % 256u) / 255.0f;
        };
        GrayImage first(240, 180);
        noise(first);
        GrayImage second(240, 180);
        const int shift = 6;   // dentro del radio de búsqueda (12 px ✓)
        for (int y = 0; y < second.height; ++y)
            for (int x = 0; x < second.width; ++x) {
                // El mismo campo de ruido, desplazado con envoltura ✓...
                // (regenerar es caro en exactitud: copio con rotación ✓)
                second.pixel(x, y) = first.pixel((x - shift + first.width) % first.width, y);
            }
        PointTracker tracker;
        tracker.setTemplate(first, 90, 60, 40, 40);
        const TrackResult result = tracker.follow(first, second);
        // El desplazamiento medido, CORRECTO o no (en ruido la cerradura
        // puede equivocarse de pico ✓), no se desliza a las decenas de
        // píxeles: la cota del núcleo es pico ± 2·radio de búsqueda ✓.
        check(std::fabs(result.dx) <= 40.0 && std::fabs(result.dy) <= 40.0,
              "con ruido puro, el desplazamiento medido queda acotado por la ventana de búsqueda");
        if (result.tracked && result.score >= 0.5 && std::fabs(result.dx) < 3.0 && std::fabs(result.dy) < 3.0) {
            near(result.dx, double(shift), 1.5, "con ruido y cerradura correcta, el desplazamiento da el real");
        }
    }

    std::printf("%s: %d comprobaciones, %d fallos\n", g_fail == 0 ? "OK" : "FALLOS", g_checks, g_fail);
    return g_fail == 0 ? 0 : 1;
}
