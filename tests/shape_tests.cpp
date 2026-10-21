// Deathcore Studio · Pruebas del dibujo de formas y su recorte de trazados.
//
// Comprueba que una forma se dibuja del tamaño que dice (una fracción del
// lado corto del lienzo) y que el «recorte de trazados» (como el de After
// Effects) recorta el contorno por su longitud: el área dibujada baja en la
// misma proporción que el rango, y el relleno NO se recorta.
#include "shape_render.h"
#include "mask_render.h"

#include <cmath>
#include <cstdio>
#include <vector>

using namespace dcore::studio;

namespace {
int g_fail = 0;
int g_checks = 0;

void check(bool ok, const char* what) {
    ++g_checks;
    if (ok) return;
    ++g_fail;
    std::printf("[FALLO] %s\n", what);
}

void checkNear(double got, double want, double tol, const char* what) {
    ++g_checks;
    const double d = std::fabs(got - want);
    if (d <= tol) return;
    ++g_fail;
    std::printf("[FALLO] %s (obtenido %.1f, esperado %.1f +- %.1f)\n", what, got, want, tol);
}

// Cuántos píxeles con contenido hay en el fotograma.
size_t painted(const std::vector<uint8_t>& px) {
    size_t n = 0;
    for (size_t i = 3; i < px.size(); i += 4)
        if (px[i] > 16) ++n;
    return n;
}
} // namespace

int main() {
    const int W = 1080, H = 1080;
    std::vector<uint8_t> px(size_t(W) * H * 4, 0);

    // Una elipse de 0,6 × 0,4 del lienzo, solo con contorno.
    ShapeStyle s;
    s.type = QStringLiteral("ellipse");
    s.w = 0.6; s.h = 0.4;
    s.fill = false;
    s.stroke = true;
    s.strokeColor = QColor(255, 255, 255);
    s.strokeWidth = 16;

    if (!renderShapeFrame(s, 0.0, W, H, px.data())) {
        std::printf("[FALLO] no se pudo dibujar la forma\n");
        return 1;
    }
    const size_t full = painted(px);
    check(full > 1000, "la elipse se dibuja (no sale un punto)");

    // El tamaño: el ancho de la elipse es el 60 % del lado corto.
    const QRectF b = shapeBounds(s, W, H);
    checkNear(b.width(), 0.6, 0.02, "la elipse ocupa el 60 % del ancho");
    checkNear(b.height(), 0.4, 0.02, "la elipse ocupa el 40 % del alto");

    // El recorte al 60 %: se dibuja el 60 % del contorno.
    ShapeStyle t = s;
    t.trim = true;
    t.trimStart = 0.0; t.trimEnd = 0.6; t.trimOffset = 0.0;
    std::fill(px.begin(), px.end(), 0);
    check(renderShapeFrame(t, 0.0, W, H, px.data()), "se dibuja la forma recortada");
    const double ratio = double(painted(px)) / double(full);
    checkNear(ratio, 0.6, 0.08, "el recorte al 60 % dibuja el 60 % del contorno");

    // Un recorte del 30 % dibuja menos que uno del 60 %.
    ShapeStyle t3 = s;
    t3.trim = true; t3.trimStart = 0.0; t3.trimEnd = 0.3; t3.trimOffset = 0.0;
    std::fill(px.begin(), px.end(), 0);
    renderShapeFrame(t3, 0.0, W, H, px.data());
    check(painted(px) < painted(px) * 0 + full * 0.45, "un recorte más corto dibuja menos");

    // El desplazamiento gira el recorte: con 180 grados se ve la otra mitad,
    // así que se dibuja otro tanto (pero en el lado contrario).
    ShapeStyle t180 = s;
    t180.trim = true; t180.trimStart = 0.0; t180.trimEnd = 0.6; t180.trimOffset = 180.0;
    std::fill(px.begin(), px.end(), 0);
    renderShapeFrame(t180, 0.0, W, H, px.data());
    checkNear(double(painted(px)) / double(full), 0.6, 0.08, "el desplazamiento no cambia la cantidad dibujada");

    // El recorte no toca el relleno: con relleno, el área sigue siendo la del
    // relleno (el recorte solo afecta al contorno).
    ShapeStyle f = s;
    f.fill = true;
    f.fillColor = QColor(255, 0, 0);
    std::fill(px.begin(), px.end(), 0);
    renderShapeFrame(f, 0.0, W, H, px.data());
    const size_t filled = painted(px);
    ShapeStyle ft = f;
    ft.trim = true; ft.trimStart = 0.0; ft.trimEnd = 0.5;
    std::fill(px.begin(), px.end(), 0);
    renderShapeFrame(ft, 0.0, W, H, px.data());
    check(painted(px) > filled * 0.95, "el recorte no recorta el relleno");


    // ── Máscaras vectoriales ──────────────────────────────────────────
    {
        // La máscara por defecto: la mitad del lienzo, centrada ✓.
        const dcore::Path p = defaultMaskPath(400, 400);
        check(p.vertices.size() == 4, "la máscara por defecto es un rectángulo de 4 vértices");
        // El camino está en el espacio del lienzo; al rasterizarlo se escala
        // al tamaño del dibujo ✓ (aquí, la mitad ✓).
        dcore::Path scaled = p;
        const int Mw = 200, Mh = 200;   // el tamaño del dibujo ✓
        const double k = double(Mw) / 400.0;   // del lienzo al dibujo ✓
        for (dcore::PathVertex& v : scaled.vertices) { v.x = float(v.x * k); v.y = float(v.y * k); }

        // Al rasterizarla: dentro hay alfa (255) y fuera no (0) ✓.
        std::vector<uint8_t> px(size_t(Mw) * Mh * 4, 0);
        check(renderMask(scaled, Mw, Mh, 0.f, 0.f, 1.f, false, px.data()), "la máscara se rasteriza");
        auto alfa = [&](int x, int y) { return px[(size_t(y) * Mw + x) * 4 + 3]; };
        // El rectángulo escalado cubre de x=50 a x=100 (la mitad derecha del
        // centro ✓) y toda la altura ✓.
        check(alfa(70, 100) == 255, "dentro de la máscara hay cobertura");
        check(alfa(20, 100) == 0, "fuera de la máscara no hay cobertura");
        check(alfa(70, 60) == 255, "tambien arriba");
        check(alfa(70, 140) == 255, "tambien abajo");
        check(alfa(70, 180) == 0, "y por debajo del rectángulo, no");

        // Invertida: al revés ✓.
        std::fill(px.begin(), px.end(), 0);
        renderMask(scaled, Mw, Mh, 0.f, 0.f, 1.f, true, px.data());
        check(alfa(70, 100) == 0, "la máscara invertida quita la cobertura de dentro");
        check(alfa(20, 100) == 255, "la máscara invertida la pone fuera");

        // Con opacidad: la cobertura baja ✓.
        std::fill(px.begin(), px.end(), 0);
        renderMask(scaled, Mw, Mh, 0.f, 0.f, 0.5f, false, px.data());
        check(alfa(70, 100) > 120 && alfa(70, 100) < 136, "la opacidad de la máscara se aplica");
    }

    if (g_fail) {
        std::printf("dcore_shape_tests: %d fallos de %d comprobaciones\n", g_fail, g_checks);
        return 1;
    }
    std::printf("dcore_shape_tests: %d comprobaciones, 0 fallos\n", g_checks);
    return 0;
}
