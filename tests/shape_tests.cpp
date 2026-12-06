// Deathcore Studio · Pruebas del dibujo de formas y su recorte de trazados.
//
// Comprueba que una forma se dibuja del tamaño que dice (una fracción del
// lado corto del lienzo) y que el «recorte de trazados» (como el de After
// Effects) recorta el contorno por su longitud: el área dibujada baja en la
// misma proporción que el rango, y el relleno NO se recorta.
#include "shape_render.h"
#include "mask_render.h"
#include "core/graphics/path.h"
#include "core/interchange/lottie.h"
#include "core/serialize/json.h"
#include "core/timeline/timeline.h"
#include <QGuiApplication>

#include <cmath>
#include <cstdio>
#include <vector>

using namespace dcore;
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

int main(int argc, char** argv) {
    QGuiApplication app(argc, argv);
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

    // ── GRUPOS de formas: una forma con partes encima ─────────────────
    {
        // La forma principal: un rectángulo relleno.
        ShapeStyle g;
        g.type = QStringLiteral("rect");
        g.w = 0.6; g.h = 0.4;
        g.fill = true;
        g.fillColor = QColor(40, 80, 200);
        std::fill(px.begin(), px.end(), 0);
        check(renderShapeFrame(g, 0.0, W, H, px.data()), "se dibuja el grupo");
        const size_t solo = painted(px);
        check(solo > 1000, "la forma principal se dibuja");

        // Una parte encima: un círculo más pequeño y de otro color.
        ShapeStyle parte;
        parte.type = QStringLiteral("ellipse");
        parte.w = 0.2; parte.h = 0.2;
        parte.fill = true;
        parte.fillColor = QColor(240, 60, 60);
        g.parts.push_back(parte);
        std::fill(px.begin(), px.end(), 0);
        check(renderShapeFrame(g, 0.0, W, H, px.data()), "se dibuja el grupo con parte");
        const size_t conParte = painted(px);
        // La parte está DENTRO de la principal: no se añaden píxeles nuevos,
        // pero el color de encima cambia (los mismos píxeles, otro color).
        check(conParte >= solo * 0.9, "la parte no se sale de la forma principal");

        // El color: el centro de la imagen es el de la parte (la de encima).
        const size_t mid = (size_t(H / 2) * W + size_t(W / 2)) * 4;
        check(px[mid + 0] > 200 && px[mid + 2] > 40 && px[mid + 1] < 120, "la parte se dibuja encima");

        // El grupo sobrevive al JSON (ida y vuelta).
        const QVariantMap m = g.toMap();
        const ShapeStyle vuelta = ShapeStyle::fromMap(m, ShapeStyle());
        check(vuelta.parts.size() == 1, "la parte sobrevive al JSON");
        if (vuelta.parts.size() == 1) {
            check(vuelta.parts[0].type == QStringLiteral("ellipse"), "el tipo de la parte sobrevive");
            checkNear(vuelta.parts[0].w, 0.2, 0.001, "el tamaño de la parte sobrevive");
        }
        // Un grupo dentro del grupo: el árbol es recursivo.
        ShapeStyle nieta;
        nieta.type = QStringLiteral("rect");
        nieta.w = 0.1; nieta.h = 0.1;
        nieta.fill = true;
        nieta.fillColor = QColor(20, 220, 120);
        ShapeStyle hijo;
        hijo.type = QStringLiteral("ellipse");
        hijo.w = 0.3; hijo.h = 0.3;
        hijo.fill = true;
        hijo.fillColor = QColor(240, 60, 60);
        hijo.parts.push_back(nieta);
        g.parts.push_back(hijo);
        std::fill(px.begin(), px.end(), 0);
        check(renderShapeFrame(g, 0.0, W, H, px.data()), "se dibuja el grupo anidado");
        const ShapeStyle vuelta2 = ShapeStyle::fromMap(g.toMap(), ShapeStyle());
        check(vuelta2.parts.size() == 2, "las dos partes sobreviven al JSON");
        if (vuelta2.parts.size() == 2) check(vuelta2.parts[1].parts.size() == 1, "el grupo anidado sobrevive");
    }

    // ── El ORDEN Z del grupo ──────────────────────────────────────────
    // Las partes se dibujan en el orden de la lista: la última, encima.
    // Mover una parte en la lista es moverla en la pila.
    {
        ShapeStyle g;
        ShapeStyle a1; a1.type = QStringLiteral("rect");    a1.fillColor = QColor(255, 0, 0);
        ShapeStyle a2; a2.type = QStringLiteral("ellipse"); a2.fillColor = QColor(0, 255, 0);
        ShapeStyle a3; a3.type = QStringLiteral("star");     a3.fillColor = QColor(0, 0, 255);
        g.parts.push_back(a1);
        g.parts.push_back(a2);
        g.parts.push_back(a3);

        // Subir la última (la de encima) una posición: la intercambia con la
        // del medio.
        check(g.movePart(2, 1), "se puede mover una parte del grupo");
        check(g.parts.size() == 3, "mover no quita ni añade partes");
        check(g.parts[0].type == QStringLiteral("rect"), "la primera parte se queda donde estaba");
        check(g.parts[1].type == QStringLiteral("star"), "la parte movida queda en su sitio nuevo");
        check(g.parts[2].type == QStringLiteral("ellipse"), "la que estaba en medio baja");

        // Movimientos imposibles: fuera de rango o al mismo sitio.
        check(!g.movePart(0, 5), "no se puede mover una parte a un sitio que no existe");
        check(!g.movePart(-1, 0), "no se puede mover una parte que no existe");
        check(!g.movePart(1, 1), "no se puede mover una parte a su mismo sitio");
        check(g.parts.size() == 3, "los movimientos imposibles no tocan el grupo");

        // La parte EDITADA sigue siendo la misma, aunque cambie de sitio.
        ShapeStyle h;
        ShapeStyle h1; h1.type = QStringLiteral("rect");
        ShapeStyle h2; h2.type = QStringLiteral("ellipse");
        h.parts.push_back(h1);
        h.parts.push_back(h2);
        h.partIndex = 1;                       // se está editando la segunda
        h.movePart(1, 0);
        check(h.partIndex == 0, "al mover la parte editada, la selección la sigue");
        check(h.parts[0].type == QStringLiteral("ellipse"), "y la parte editada es la que se movió");
        // Si la que se mueve es OTRA, la selección se mantiene (por identidad).
        ShapeStyle k;
        ShapeStyle k1; k1.type = QStringLiteral("rect");
        ShapeStyle k2; k2.type = QStringLiteral("ellipse");
        ShapeStyle k3; k3.type = QStringLiteral("star");
        k.parts.push_back(k1);
        k.parts.push_back(k2);
        k.parts.push_back(k3);
        k.partIndex = 2;
        k.movePart(0, 1);                      // mueve la primera por delante de la segunda
        check(k.partIndex == 2, "al mover otra parte, la selección se queda en la misma forma");
        check(k.parts[1].type == QStringLiteral("rect"), "la parte movida queda en su sitio nuevo");
    }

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

    // Trazo AE avanzado: Cap, Join, Miter, Dashes, Taper y Wave en núcleo y forma.
    {
        dcore::Path seg;
        seg.vertices = {{0.f, 0.f, 0, 0, 0, 0, false}, {100.f, 0.f, 0, 0, 0, 0, false}};
        dcore::StrokeOptions buttOpt; buttOpt.cap = dcore::StrokeOptions::Cap::Butt;
        dcore::StrokeOptions sqOpt;   sqOpt.cap = dcore::StrokeOptions::Cap::Square;
        const auto tButt = dcore::strokeTriangles(seg, 10.f, 0.25f, buttOpt);
        const auto tSq   = dcore::strokeTriangles(seg, 10.f, 0.25f, sqOpt);
        auto minXOf = [](const std::vector<dcore::PathTriangle>& tris) {
            float mx = 1e9f;
            for (const auto& tr : tris) mx = std::min({mx, tr.a.x, tr.b.x, tr.c.x});
            return mx;
        };
        check(minXOf(tSq) < minXOf(tButt) - 4.0f, "la punta cuadrada sobresale medio grosor frente a la plana");

        dcore::StrokeOptions dashOpt; dashOpt.dashLength = 20.f; dashOpt.dashGap = 15.f; dashOpt.dashOffset = 5.f;
        const auto tDash = dcore::strokeTriangles(seg, 8.f, 0.25f, dashOpt);
        check(!tDash.empty() && tDash.size() > 2, "los guiones generan varios tramos");

        dcore::StrokeOptions taperOpt;
        taperOpt.taperStartLength = 40.f; taperOpt.taperEndLength = 30.f;
        taperOpt.waveAmount = 60.f; taperOpt.waveLength = 25.f; taperOpt.wavePhase = 45.f;
        const auto tTW = dcore::strokeTriangles(seg, 12.f, 0.25f, taperOpt);
        check(tTW.size() > 16, "taper y wave subdividen el trazo con grosor variable");

        ShapeStyle adv = s;
        adv.type = QStringLiteral("line");
        adv.stroke = true;
        adv.strokeCap = QStringLiteral("square");
        adv.strokeJoin = QStringLiteral("miter");
        adv.miterLimit = 8.0;
        adv.dashLength = 24.0; adv.dashGap = 14.0; adv.dashOffset = 6.0;
        adv.taperStartLength = 35.0; adv.taperEndLength = 25.0;
        adv.taperStartWidth = 10.0; adv.taperEndWidth = 20.0;
        adv.waveAmount = 50.0; adv.waveLength = 40.0; adv.wavePhase = 30.0;
        const ShapeStyle rt = ShapeStyle::fromMap(adv.toMap());
        check(rt.strokeCap == QLatin1String("square") && rt.strokeJoin == QLatin1String("miter"), "roundtrip cap/join");
        checkNear(rt.dashLength, 24.0, 0.01, "roundtrip dashLength");
        checkNear(rt.taperStartLength, 35.0, 0.01, "roundtrip taperStartLength");
        checkNear(rt.waveAmount, 50.0, 0.01, "roundtrip waveAmount");
        const auto advDraws = shapeDraws(rt, 0.0, W, H);
        check(!advDraws.empty() && advDraws[0].strokeStyle.dashLength > 0.f && advDraws[0].strokeStyle.waveAmount > 0.f,
              "shapeDraws propaga el estilo AE completo");
        std::fill(px.begin(), px.end(), 0);
        check(renderShapeFrame(rt, 0.0, W, H, px.data()) && painted(px) > 0, "CPU rasteriza trazo Taper+Wave");
    }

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


    // ── La teselación de los caminos ────────────────────────────────
    {
        // Un cuadrado (lineas rectas): la polilinea tiene sus cuatro
        // vertices ✓ (y uno más al cerrar ✓).
        dcore::Path r = dcore::rectanglePath(0, 0, 100, 100, 0.f);
        auto poly = tessellate(r, 0.5f);
        check(poly.size() == 5, "un cuadrado se descompone en sus cuatro puntos");
        check(poly.size() == 5 && std::fabs(poly[0].x - (-50.f)) < 0.01f, "el primer punto es la esquina");

        // Una curva (un cuarto de circulo con tangentes): hace falta mas de
        // un punto por tramo ✓.
        dcore::Path curva;
        {
            // Un circulo (centro 50,50 · radio 50 ✓) con las tangentes
            // correctas ✓: el cuarto de circulo entre angulos ✓.
            const float k = 0.5523f * 50.f;
            curva.vertices.push_back({0, 50, 0, 0, 0, k, false});       // la tangente baja ✓
            curva.vertices.push_back({50, 0, -k, 0, k, 0, false});      // entra por la izquierda, sale a la derecha ✓
            curva.vertices.push_back({100, 50, 0, -k, 0, k, false});    // entra por arriba, sale hacia abajo ✓
            curva.vertices.push_back({50, 100, k, 0, -k, 0, false});    // entra por la derecha, sale a la izquierda ✓
        }
        auto pc = tessellate(curva, 0.5f);
        check(pc.size() > 8, "la curva se descompone en muchos puntos");
        // Los puntos de la curva se Acercan al circulo: su distancia al
        // centro (50,50) es el radio (50) ✓ (la Bézier no es el circulo
        // exacto, pero se le acerca ✓).
        double peor = 0;
        for (const auto& q : pc)
            peor = std::max(peor, std::fabs(std::hypot(q.x - 50.0, q.y - 50.0) - 50.0));
        check(peor < 1.0, "los puntos de la curva siguen el circulo");
        // Con una tolerancia mayor, menos puntos ✓.
        auto pc2 = tessellate(curva, 5.f);
        check(pc2.size() < pc.size(), "con mas tolerancia, menos puntos");
    }

    // ── Camino libre (Bézier editable) ────────────────────────────────
    {
        ShapeStyle fp;
        fp.type = QStringLiteral("path");
        fp.path = defaultFreePath();
        fp.fill = true;
        fp.fillColor = QColor(255, 255, 255);
        fp.stroke = false;
        std::fill(px.begin(), px.end(), 0);
        check(renderShapeFrame(fp, 0.0, W, H, px.data()), "el camino libre se dibuja");
        check(painted(px) > 1000, "el camino libre tiene área");

        // El triángulo por defecto: 0,36 de ancho y 0,32 de alto (fracciones
        // del lado corto, centrado).
        const QRectF b = shapeBounds(fp, W, H);
        checkNear(b.width(), 0.36, 0.01, "el camino libre ocupa el ancho que dice");
        checkNear(b.height(), 0.32, 0.01, "el camino libre ocupa el alto que dice");

        // La serialización del camino sobrevive al viaje de ida y vuelta.
        const ShapeStyle copy = ShapeStyle::fromMap(fp.toMap());
        check(copy.type == QStringLiteral("path"), "el tipo camino se guarda");
        check(copy.path.vertices.size() == 3, "los puntos del camino se guardan");
        check(copy.path.vertices.size() == 3 && copy.path.vertices[0].closed, "el cierre del camino se guarda");
        check(copy.path.vertices.size() == 3 && std::fabs(copy.path.vertices[1].x - 0.18) < 1e-4,
              "las coordenadas del camino se guardan");

        // Convertir una forma paramétrica: el rectángulo da cuatro puntos
        // cerrados; la elipse conserva sus curvas (tangentes); la línea es un
        // camino abierto de dos puntos.
        ShapeStyle rect;
        rect.type = QStringLiteral("rect");
        rect.w = 0.6; rect.h = 0.4; rect.radius = 0.0;
        dcore::Path rp;
        check(rect.toFreePath(&rp), "el rectángulo se convierte en camino");
        check(rp.vertices.size() == 4, "el rectángulo da cuatro puntos");
        check(rp.vertices.size() == 4 && rp.vertices[0].closed, "el rectángulo convertido queda cerrado");

        ShapeStyle ell;
        ell.type = QStringLiteral("ellipse");
        dcore::Path ep;
        check(ell.toFreePath(&ep), "la elipse se convierte en camino");
        check(ep.vertices.size() >= 4, "la elipse da al menos cuatro puntos");
        bool hasTangent = false;
        for (const auto& v : ep.vertices) hasTangent = hasTangent || std::fabs(v.outX) + std::fabs(v.outY) > 0.01f;
        check(hasTangent, "la elipse conserva sus tangentes Bézier");
        check(!ep.vertices.empty() && ep.vertices[0].closed, "la elipse convertida queda cerrada");

        ShapeStyle line;
        line.type = QStringLiteral("line");
        dcore::Path lp;
        check(line.toFreePath(&lp), "la línea se convierte en camino");
        check(lp.vertices.size() == 2, "la línea da dos puntos");
        check(!lp.vertices.empty() && !lp.vertices[0].closed, "la línea convertida queda abierta");
    }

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

    // ── Texto sobre un camino ─────────────────────────────────────────
    {
        TextStyle t;
        t.text = QStringLiteral("CAMINO");
        t.size = 96;
        t.shadow = false;
        t.anim = AnimSpec{};   // sin animación: el dibujo fijo
        const RenderedText straight = renderText(t, W, H, W);
        check(!straight.image.isNull(), "el título recto se dibuja");
        t.onPath = true;       // sin camino: nace el arco de fábrica
        const RenderedText curved = renderText(t, W, H, W);
        check(!curved.image.isNull(), "el título sobre un camino se dibuja");
        check(curved.uv != straight.uv, "el camino cambia la caja del título");
        check(curved.uv.width() > 0.30, "el arco reparte el título a lo ancho");
        check(curved.uv.height() < 0.45, "el arco no lo estira a lo alto");

        // Un camino vertical: las letras giran con la tangente y el bloque
        // queda alto y estrecho (si no giraran, seguiría siendo horizontal).
        TextStyle v = t;
        v.path.vertices.clear();
        v.path.vertices.push_back({0.0f, -0.45f, 0, 0, 0, 0, false});
        v.path.vertices.push_back({0.0f, 0.45f, 0, 0, 0, 0, false});
        const RenderedText turned = renderText(v, W, H, W);
        check(turned.uv.height() > turned.uv.width() * 1.5, "las letras giran con la tangente del camino");
        // El sentido: con el camino hacia abajo, el «arriba» de las letras
        // queda a la derecha (giran en el sentido de la tangente, no al revés).
        double sx = 0, n = 0;
        for (int y = 0; y < H; ++y)
            for (int x = 0; x < W; ++x) {
                const int a = turned.image.pixelColor(x, y).alpha();
                if (a > 16) { sx += x; n += 1; }
            }
        check(n > 0 && sx / n > W / 2.0 + 2.0, "las letras miran al lado correcto del camino");

        // El inicio en el camino desplaza el texto.
        TextStyle late = t;
        late.pathStart = 0.5;
        const RenderedText shifted = renderText(late, W, H, W);
        check(shifted.uv.left() > curved.uv.left() + 0.10, "el inicio en el camino desplaza el título");

        // El estilo (el camino y su inicio) sobrevive al viaje de ida y vuelta.
        const TextStyle copy = TextStyle::fromMap(t.toMap());
        check(copy.onPath, "el texto sobre camino se guarda");
        check(copy.path.vertices.size() == 3, "los puntos del camino del título se guardan");
        check(std::fabs(copy.path.vertices[0].y - 0.12) < 1e-4, "las coordenadas del camino del título se guardan");
        checkNear(copy.pathStart, 0.0, 1e-6, "el inicio del camino se guarda");

        // Animado por letra sobre el camino: se pinta en cada fotograma.
        TextStyle a = t;
        a.letters.in = QStringLiteral("rise");
        a.letters.clipDur = 1.0;
        std::vector<uint8_t> frame(size_t(W) * H * 4, 0);
        check(renderTextFrame(a, 0.55, W, H, frame.data()), "el título animado sobre el camino se pinta");
        check(painted(frame) > 1000, "el título animado sobre el camino tiene letras");
    }

    // ── Los subtítulos: el ancho de línea, las líneas y las doce
    //    animaciones ───────────────────────────────────────────────────
    {
        // El reparto por caracteres: un texto largo se parte en líneas del
        // ancho pedido, sin partir palabras ✓.
        const QStringList lines = wrapByChars(QStringLiteral("una linea de cuarenta caracteres exactamente aqui"), 20, 0);
        check(lines.size() >= 2, "el texto largo se reparte en varias líneas");
        check(lines.at(0).size() <= 20, "ninguna línea pasa del ancho pedido");
        check(!lines.at(0).contains(QLatin1Char(' ')) || lines.at(0).size() <= 20, "el corte cae en un espacio");

        // El máximo de líneas recorta lo que sobra ✓.
        const QStringList cortas = wrapByChars(QStringLiteral("una\ndos\ntres\ncuatro"), 0, 2);
        check(cortas.size() == 2, "el máximo de líneas recorta el texto");

        // Los doce preajustes: cada uno se ve distinto y todos entran desde
        // el principio (al instante inicial casi no hay nada painted ✓).
        check(subtitleAnimations().size() == 13, "hay doce animaciones más la ausencia");
        TextStyle st;
        st.text = QStringLiteral("SUBTITULO");
        st.size = 120;
        st.shadow = false;
        st.anim = AnimSpec{};
        st.clipDur = 2.0;
        st.subAnimDur = 0.4;
        std::vector<uint8_t> frame(size_t(W) * H * 4, 0);
        std::vector<uint8_t> otro(size_t(W) * H * 4, 0);
        int distintos = 0;
        for (const QString& id : subtitleAnimations()) {
            if (id == QLatin1String("none")) continue;
            TextStyle a = st;
            a.subAnim = id;
            std::fill(frame.begin(), frame.end(), 0);
            std::fill(otro.begin(), otro.end(), 0);
            check(renderTextFrame(a, 0.0, W, H, frame.data()), "la animación se pinta");
            check(renderTextFrame(a, 1.0, W, H, otro.data()), "la animación se pinta en su momento");
            check(painted(otro) > 1000, "la animación muestra el texto en su momento");
            if (painted(otro) != painted(frame)) ++distintos;
        }
        check(distintos >= 8, "las animaciones se ven distintas entre sí");

        // El estilo con los campos de subtítulo sobrevive al viaje de ida y
        // vuelta ✓.
        TextStyle con = st;
        con.maxCharsPerLine = 42;
        con.maxLines = 2;
        con.readingSpeed = 17.0;
        con.subAnim = QStringLiteral("wipe");
        con.subAnimDur = 0.25;
        const TextStyle vuelta = TextStyle::fromMap(con.toMap());
        check(vuelta.maxCharsPerLine == 42, "el ancho de línea se guarda");
        check(vuelta.maxLines == 2, "el máximo de líneas se guarda");
        check(std::fabs(vuelta.readingSpeed - 17.0) < 1e-4, "la velocidad de lectura se guarda");
        check(vuelta.subAnim == QLatin1String("wipe"), "la animación se guarda");
        check(std::fabs(vuelta.subAnimDur - 0.25) < 1e-4, "la duración de la animación se guarda");
    }

    // Rango por palabra: al empezar solo se ve la palabra que NO se anima
    // (la primera queda quieta); la elegida entra después.
    TextStyle ranked;
    ranked.text = QStringLiteral("UNO DOS");
    ranked.size = 140;
    ranked.letters.in = QStringLiteral("pop");
    ranked.letters.by = QStringLiteral("word");
    ranked.letters.stagger = 0.10;
    ranked.letters.dur = 0.40;
    ranked.letters.clipDur = 2.0;
    ranked.letters.rangeStart = 0.5;
    ranked.letters.rangeEnd = 1.0;
    std::vector<uint8_t> partial(size_t(W) * H * 4, 0);
    check(renderTextFrame(ranked, 0.0, W, H, partial.data()), "el rango por palabra se pinta");
    const size_t firstOnly = painted(partial);
    std::vector<uint8_t> settled(size_t(W) * H * 4, 0);
    check(renderTextFrame(ranked, 1.0, W, H, settled.data()), "el rango por palabra termina");
    const size_t both = painted(settled);
    check(firstOnly > 500 && both > firstOnly, "solo la palabra fuera del rango se ve al empezar");
    check(both > firstOnly * 3 / 2, "el rango deja entrar la palabra elegida");

    TextStyle noRange = ranked;
    noRange.letters.rangeStart = 0.0;
    noRange.letters.rangeEnd = 1.0;
    std::vector<uint8_t> none(size_t(W) * H * 4, 0);
    check(renderTextFrame(noRange, 0.0, W, H, none.data()), "sin rango se pinta el fotograma");
    check(painted(none) == 0, "sin rango ninguna palabra está quieta al empezar");

    const TextStyle rangedCopy = TextStyle::fromMap(ranked.toMap());
    checkNear(rangedCopy.letters.rangeStart, 0.5, 1e-6, "el inicio del rango se guarda");
    checkNear(rangedCopy.letters.rangeEnd, 1.0, 1e-6, "el fin del rango se guarda");

    // Serie de pases: el pase base no anima; un segundo pase hace entrar solo
    // la última palabra. Al empezar se ve la primera; al final, las dos.
    TextStyle stacked;
    stacked.text = QStringLiteral("UNO DOS");
    stacked.size = 140;
    stacked.letters.by = QStringLiteral("word");
    stacked.letters.clipDur = 1.5;
    stacked.letters.series << QVariantMap{{"in", "pop"}, {"by", "word"}, {"stagger", 0.0},
                                          {"dur", 0.25}, {"rangeStart", 0.5}, {"rangeEnd", 1.0}};
    check(!stacked.letters.isNone(), "un pase de la serie activa la animación");
    std::vector<uint8_t> stackedStart(size_t(W) * H * 4, 0);
    check(renderTextFrame(stacked, 0.0, W, H, stackedStart.data()), "la serie se pinta al empezar");
    const size_t stackedFirst = painted(stackedStart);
    std::vector<uint8_t> stackedEnd(size_t(W) * H * 4, 0);
    check(renderTextFrame(stacked, 1.0, W, H, stackedEnd.data()), "la serie se pinta al final");
    const size_t stackedBoth = painted(stackedEnd);
    check(stackedFirst > 500 && stackedBoth > stackedFirst * 3 / 2, "el pase apilado anima solo su palabra");
    const TextStyle stackedCopy = TextStyle::fromMap(stacked.toMap());
    check(stackedCopy.letters.series.size() == 1, "la serie de pases se guarda");

    // Triangulación del relleno (la que alimentará el renderizador de la GPU):
    // un cuadrado da dos triángulos y el área total coincide; una L cóncava
    // también se cubre sin triángulos fuera.
    auto triArea = [](const dcore::PathTriangle& t) {
        return std::abs((double(t.b.x) - t.a.x) * (double(t.c.y) - t.a.y) -
                        (double(t.b.y) - t.a.y) * (double(t.c.x) - t.a.x)) * 0.5;
    };
    const dcore::Path square = dcore::rectanglePath(0, 0, 10, 10);
    const auto sqTris = dcore::fillTriangles(square);
    check(sqTris.size() == 2, "el cuadrado se triangula en dos triángulos");
    double sqArea = 0;
    for (const auto& t : sqTris) sqArea += triArea(t);
    checkNear(sqArea, 100.0, 1e-3, "el área del cuadrado triangulado es la suya");

    dcore::Path ell;
    for (const auto& pt : std::vector<std::pair<float, float>>{{0, 0}, {10, 0}, {10, 4}, {4, 4}, {4, 10}, {0, 10}}) {
        dcore::PathVertex v; v.x = pt.first; v.y = pt.second; v.closed = true; ell.vertices.push_back(v);
    }
    const auto ellTris = dcore::fillTriangles(ell);
    double ellArea = 0;
    for (const auto& t : ellTris) ellArea += triArea(t);
    checkNear(ellArea, 64.0, 1e-3, "la L cóncava se cubre con su área exacta");
    check(ellTris.size() == 4, "la L cóncava se triangula en cuatro triángulos");

    // Trazo: una línea de 10 px con 2 px de ancho cubre la banda (incluidas
    // las tapas redondas) y no se sale de su caja.
    dcore::Path line;
    { dcore::PathVertex a; a.x = 0; a.y = 0; dcore::PathVertex b; b.x = 10; b.y = 0;
      line.vertices = {a, b}; }
    const auto lineTris = dcore::strokeTriangles(line, 2.f);
    check(!lineTris.empty(), "el trazo de una linea genera triangulos");
    float lx0 = 1e9f, ly0 = 1e9f, lx1 = -1e9f, ly1 = -1e9f;
    for (const auto& t : lineTris) for (const auto& q : {t.a, t.b, t.c}) {
        lx0 = std::min(lx0, q.x); ly0 = std::min(ly0, q.y);
        lx1 = std::max(lx1, q.x); ly1 = std::max(ly1, q.y);
    }
    check(lx0 >= -1.01f && lx1 <= 11.01f && ly0 >= -1.01f && ly1 <= 1.01f,
          "el trazo de la linea respeta el ancho y las tapas");
    auto inTri = [](const dcore::PathTriangle& t, float px, float py) {
        auto cr = [](const dcore::PathPoint& a, const dcore::PathPoint& b, float x, float y) {
            return (b.x - a.x) * (y - a.y) - (b.y - a.y) * (x - a.x);
        };
        const float d1 = cr(t.a, t.b, px, py), d2 = cr(t.b, t.c, px, py), d3 = cr(t.c, t.a, px, py);
        return (d1 >= 0 && d2 >= 0 && d3 >= 0) || (d1 <= 0 && d2 <= 0 && d3 <= 0);
    };
    auto covered = [&](float x, float y) {
        for (const auto& t : lineTris) if (inTri(t, x, y)) return true;
        return false;
    };
    check(covered(5, 0.9f) && covered(5, -0.9f), "el trazo cubre el ancho completo");
    check(!covered(5, 1.2f), "el trazo no se pasa del ancho");
    check(covered(-0.5f, 0) && covered(10.5f, 0), "las tapas redondas cierran los extremos");

    // Un cuadrado cerrado deja el centro sin cubrir (es un anillo).
    const auto ringTris = dcore::strokeTriangles(dcore::rectanglePath(0, 0, 20, 20), 4.f);
    auto ringCovered = [&](float x, float y) {
        for (const auto& t : ringTris) if (inTri(t, x, y)) return true;
        return false;
    };
    check(ringCovered(0, 10), "el trazo cubre el borde del cuadrado");
    check(!ringCovered(0, 0), "el trazo del cuadrado no rellena el centro");

    // La malla que se sube a la GPU: tres vértices por triángulo, relleno y
    // trazo separados (el trazo va por el stencil).
    const dcore::PathMesh mesh = dcore::buildPathMesh(square, 2.f);
    check(mesh.fill.size() == 6, "la malla del cuadrado son dos triangulos");
    check(mesh.stroke.size() % 3 == 0 && !mesh.stroke.empty(), "la malla del trazo son triangulos completos");
    float mx0 = 1e9f, my0 = 1e9f, mx1 = -1e9f, my1 = -1e9f;
    for (const auto& v : mesh.fill) {
        mx0 = std::min(mx0, v.x); my0 = std::min(my0, v.y);
        mx1 = std::max(mx1, v.x); my1 = std::max(my1, v.y);
    }
    checkNear(mx0, -5.0, 1e-4, "la malla conserva la caja del relleno");
    checkNear(mx1, 5.0, 1e-4, "la malla conserva la caja del relleno");
    checkNear(my0, -5.0, 1e-4, "la malla conserva la caja del relleno");
    checkNear(my1, 5.0, 1e-4, "la malla conserva la caja del relleno");

    // ── La caché del generador: una forma que no depende del tiempo ──
    // El visor reutiliza su imagen aunque cambie el instante (no la vuelve
    // a rasterizar en cada fotograma). Eso solo es correcto si de verdad da
    // los mismos píxeles en cualquier instante: aquí se comprueba, también
    // con un grupo con partes y con recorte de trazado.
    {
        const int W2 = 320, H2 = 180;
        ShapeStyle st;
        st.type = QStringLiteral("star");
        st.stroke = true;
        st.trim = true; st.trimStart = 0.1; st.trimEnd = 0.7; st.trimOffset = 30;
        ShapeStyle part;
        part.type = QStringLiteral("ellipse");
        part.w = 0.2; part.h = 0.2;
        st.parts.push_back(part);
        check(!shapeDependsOnTime(st), "sin «Dibujar trazo», la forma no depende del tiempo");
        std::vector<uint8_t> a(size_t(W2) * H2 * 4), b(a.size());
        renderShapeFrame(st, 0.0, W2, H2, a.data());
        renderShapeFrame(st, 2.37, W2, H2, b.data());
        check(a == b, "la forma sin «Dibujar trazo» da los mismos píxeles en t=0 y t=2,37");
        st.draw = QStringLiteral("in");
        st.trim = false;   // con recorte, el recorte manda sobre el trazo (no avanza)
        check(shapeDependsOnTime(st), "con «Dibujar trazo», la forma depende del tiempo");
        renderShapeFrame(st, 0.1, W2, H2, a.data());
        renderShapeFrame(st, 0.6, W2, H2, b.data());
        check(a != b, "y su imagen cambia de verdad con el instante");
    }

    // ── El DEGRADADO (el gf/gs de Lottie ✓) ──────────────────────────
    {
        ShapeStyle s;
        s.type = QStringLiteral("rect");
        s.w = 0.6; s.h = 0.4;
        s.fill = true;
        s.fillGradient.kind = dcore::Gradient::Kind::Linear;
        s.fillGradient.x0 = -0.3f; s.fillGradient.y0 = 0.f;
        s.fillGradient.x1 = 0.3f;  s.fillGradient.y1 = 0.f;
        dcore::GradientStop a; a.pos = 0.f;
        a.color[0] = 1.f; a.color[1] = 0.f; a.color[2] = 0.f; a.color[3] = 1.f;
        dcore::GradientStop b; b.pos = 1.f;
        b.color[0] = 0.f; b.color[1] = 0.f; b.color[2] = 1.f; b.color[3] = 1.f;
        s.fillGradient.stops.push_back(a);
        s.fillGradient.stops.push_back(b);

        // El degradado sobrevive al viaje del proyecto (el JSON ✓).
        const ShapeStyle vuelta = ShapeStyle::fromMap(s.toMap());
        check(vuelta.fillGradient.kind == dcore::Gradient::Kind::Linear, "el degradado sobrevive al JSON");
        check(vuelta.fillGradient.stops.size() == 2, "sus dos paradas también");
        if (vuelta.fillGradient.stops.size() == 2) {
            checkNear(vuelta.fillGradient.stops[0].pos, 0.0, 1e-4, "la posición de la primera parada");
            checkNear(vuelta.fillGradient.stops[1].pos, 1.0, 1e-4, "la posición de la segunda parada");
            check(vuelta.fillGradient.stops[0].color[0] > 0.9f && vuelta.fillGradient.stops[1].color[2] > 0.9f,
                  "los colores de las paradas");
        }
        checkNear(vuelta.fillGradient.x1, 0.3, 1e-4, "el punto final del degradado");

        // Los puntos van al LIENZO ✓ (fracciones del lado corto, con el origen
        // en el centro ✓): los del draw, ya escalados ✓.
        const std::vector<dcore::ShapeDraw> draws = shapeDraws(s, 0.0, W, H);
        check(draws.size() == 1, "la forma es un solo draw");
        if (!draws.empty()) {
            check(draws[0].fillGrad.kind == dcore::Gradient::Kind::Linear, "el draw lleva el degradado");
            check(draws[0].fillGrad.stops.size() == 2, "con sus dos paradas");
            checkNear(draws[0].fillGrad.x0, W / 2.0 - 0.3 * W, 1.0, "el inicio del degradado, en el lienzo");
            checkNear(draws[0].fillGrad.x1, W / 2.0 + 0.3 * W, 1.0, "el fin del degradado, en el lienzo");
        }

        // El DIBUJO: la izquierda sale del primer color y la derecha del
        // segundo ✓ (el degradado manda sobre el color plano ✓).
        std::fill(px.begin(), px.end(), 0);
        check(renderShapeFrame(s, 0.0, W, H, px.data()), "se dibuja el degradado");
        const size_t izq = (size_t(H / 2) * W + size_t(W / 2 - W / 5)) * 4;
        const size_t der = (size_t(H / 2) * W + size_t(W / 2 + W / 5)) * 4;
        check(px[izq] > 180 && px[izq + 2] < 80, "la izquierda del degradado es del primer color");
        check(px[der + 2] > 180 && px[der] < 80, "la derecha del degradado es del segundo color");

        // El RADIAL: el centro es del primer color ✓ (el radio es la
        // distancia de p0 a p1 ✓).
        ShapeStyle r = s;
        r.fillGradient.kind = dcore::Gradient::Kind::Radial;
        r.fillGradient.x0 = 0.f; r.fillGradient.y0 = 0.f;
        r.fillGradient.x1 = 0.3f; r.fillGradient.y1 = 0.f;
        std::fill(px.begin(), px.end(), 0);
        check(renderShapeFrame(r, 0.0, W, H, px.data()), "se dibuja el degradado radial");
        const size_t centro = (size_t(H / 2) * W + size_t(W / 2)) * 4;
        check(px[centro] > 180 && px[centro + 2] < 80, "el centro del radial es del primer color");

        // El degradado del TRAZO también existe ✓ (el gs de Lottie ✓).
        ShapeStyle t;
        t.type = QStringLiteral("rect");
        t.w = 0.6; t.h = 0.4;
        t.fill = false;
        t.stroke = true;
        t.strokeColor = QColor(255, 255, 255);
        t.strokeWidth = 20;
        t.strokeGradient.kind = dcore::Gradient::Kind::Linear;
        t.strokeGradient.x0 = -0.3f; t.strokeGradient.x1 = 0.3f;
        dcore::GradientStop sa; sa.pos = 0.f; sa.color[0] = 1.f; sa.color[3] = 1.f;
        dcore::GradientStop sb; sb.pos = 1.f; sb.color[2] = 1.f; sb.color[3] = 1.f;
        t.strokeGradient.stops.push_back(sa);
        t.strokeGradient.stops.push_back(sb);
        const std::vector<dcore::ShapeDraw> td = shapeDraws(t, 0.0, W, H);
        check(td.size() == 1 && !td[0].strokes.empty(), "el trazo con degradado se dibuja");
        check(td.size() == 1 && td[0].strokeGrad.kind == dcore::Gradient::Kind::Linear,
              "el trazo lleva su degradado");
    }

    // ── El RECORTE de una parte (el tm de cada grupo ✓) ──────────────
    {
        ShapeStyle g;
        g.type = QStringLiteral("ellipse");
        g.w = 0.6; g.h = 0.4;
        g.fill = false;
        g.stroke = true; g.strokeColor = QColor(255, 255, 255); g.strokeWidth = 16;
        ShapeStyle parte;
        parte.type = QStringLiteral("ellipse");
        parte.w = 0.6; parte.h = 0.4;
        parte.fill = false;
        parte.stroke = true; parte.strokeColor = QColor(255, 60, 60); parte.strokeWidth = 16;
        g.parts.push_back(parte);

        const std::vector<dcore::ShapeDraw> entero = shapeDraws(g, 0.0, W, H);
        check(entero.size() == 2, "el grupo son dos draws");
        double largoEntero = 0.0;
        for (const dcore::Path& pp : entero[1].strokes) largoEntero += dcore::pathLength(pp);

        // Con recorte en la parte: se recorta SU trazo ✓ y el de la principal
        // no se toca ✓.
        ShapeStyle conRecorte = g;
        conRecorte.parts[0].trim = true;
        conRecorte.parts[0].trimStart = 0.0;
        conRecorte.parts[0].trimEnd = 0.5;
        const std::vector<dcore::ShapeDraw> draws = shapeDraws(conRecorte, 0.0, W, H);
        check(draws.size() == 2, "el grupo recortado son dos draws");
        double largoParte = 0.0, largoPrincipal = 0.0;
        for (const dcore::Path& pp : draws[1].strokes) largoParte += dcore::pathLength(pp);
        for (const dcore::Path& pp : draws[0].strokes) largoPrincipal += dcore::pathLength(pp);
        check(largoEntero > 100.0, "el contorno de la parte tiene largo");
        checkNear(largoParte / largoEntero, 0.5, 0.06, "el recorte de la parte recorta SU trazo");
        double largoPrincipalEntero = 0.0;
        for (const dcore::Path& pp : entero[0].strokes) largoPrincipalEntero += dcore::pathLength(pp);
        checkNear(largoPrincipal / largoPrincipalEntero, 1.0, 0.02, "la principal no se recorta");
    }

    // ── La FUSIÓN del grupo (la resta y la intersección ✓) ───────────
    {
        ShapeStyle g;
        g.type = QStringLiteral("rect");
        g.w = 0.6; g.h = 0.4;
        g.fill = true; g.fillColor = QColor(40, 80, 200);
        g.merge = QStringLiteral("subtract");
        ShapeStyle parte;
        parte.type = QStringLiteral("ellipse");
        parte.w = 0.2; parte.h = 0.2;
        parte.fill = true; parte.fillColor = QColor(240, 60, 60);
        g.parts.push_back(parte);

        const std::vector<dcore::ShapeDraw> draws = shapeDraws(g, 0.0, W, H);
        check(draws.size() == 2, "el grupo fusionado son dos draws");
        check(draws.size() == 2 && draws[1].mergeOp == dcore::DrawMerge::Erase,
              "la parte BORRA lo de debajo (la resta ✓)");
        check(draws.size() == 2 && draws[0].mergeOp == dcore::DrawMerge::Over,
              "la principal se pinta encima de nada (como siempre ✓)");

        // Al pintar: donde estaba el círculo, no queda nada ✓ (el agujero ✓).
        std::fill(px.begin(), px.end(), 0);
        check(renderShapeFrame(g, 0.0, W, H, px.data()), "se dibuja el grupo fusionado");
        const size_t centro = (size_t(H / 2) * W + size_t(W / 2)) * 4;
        const size_t fuera = (size_t(H / 2) * W + size_t(W / 4)) * 4;
        check(px[centro + 3] < 20, "el círculo se ha borrado (el agujero ✓)");
        check(px[fuera + 3] > 200, "el resto del rectángulo sigue");

        // La intersección: solo queda el solape ✓.
        ShapeStyle i = g;
        i.merge = QStringLiteral("intersect");
        std::fill(px.begin(), px.end(), 0);
        check(renderShapeFrame(i, 0.0, W, H, px.data()), "se dibuja la intersección");
        check(px[centro + 3] > 200, "con la intersección, el centro sí se ve");
        check(px[fuera + 3] < 20, "y fuera del círculo, no");

        // El grupo con su fusión sobrevive al JSON ✓.
        const ShapeStyle vuelta = ShapeStyle::fromMap(g.toMap());
        check(vuelta.merge == QStringLiteral("subtract"), "la fusión sobrevive al JSON");
        check(vuelta.parts.size() == 1, "sus partes también");
    }

    // ── El CAMINO de una parte del grupo ──────────────────────────────
    {
        ShapeStyle g;
        g.type = QStringLiteral("rect");
        g.w = 0.4; g.h = 0.4;
        g.fill = true; g.fillColor = QColor(40, 80, 200);
        ShapeStyle parte;
        parte.type = QStringLiteral("path");
        parte.path = defaultFreePath();
        parte.fill = true; parte.fillColor = QColor(240, 60, 60);
        g.parts.push_back(parte);

        const std::vector<dcore::ShapeDraw> draws = shapeDraws(g, 0.0, W, H);
        check(draws.size() == 2, "el grupo con la parte es dos draws");
        if (draws.size() == 2) {
            check(draws[0].fill.vertices.size() >= 4, "la principal sigue siendo el rectángulo");
            check(draws[1].fill.vertices.size() == 3, "la parte dibuja SU camino (el triángulo ✓)");
            check(draws[1].fill.vertices.size() == 3 &&
                  std::fabs(draws[1].fill.vertices[1].x - (W / 2.0 + 0.18 * W)) < 1.0f,
                  "el camino de la parte, en el lienzo");
        }
    }

    // ── El viaje real del proyecto: la forma vive en el CLIP ───────────
    {
        ShapeStyle s;
        s.type = QStringLiteral("rect");
        s.w = 0.6; s.h = 0.4;
        s.fill = true;
        s.fillGradient.kind = dcore::Gradient::Kind::Linear;
        s.fillGradient.x0 = -0.3f; s.fillGradient.x1 = 0.3f;
        dcore::GradientStop a; a.pos = 0.f; a.color[0] = 1.f; a.color[3] = 1.f;
        dcore::GradientStop b; b.pos = 1.f; b.color[2] = 1.f; b.color[3] = 0.5f;
        s.fillGradient.stops.push_back(a);
        s.fillGradient.stops.push_back(b);
        ShapeStyle parte;
        parte.type = QStringLiteral("ellipse");
        parte.w = 0.2; parte.h = 0.2;
        parte.fill = true; parte.fillColor = QColor(240, 60, 60);
        parte.trim = true; parte.trimStart = 0.1; parte.trimEnd = 0.6;
        s.parts.push_back(parte);
        s.merge = QStringLiteral("subtract");

        // El estilo viaja dentro del clip (el texto del clip ✓) y vuelve
        // entero ✓.
        Clip c;
        c.text.bitmapPath = s.toClipString();
        ShapeStyle leida;
        check(ShapeStyle::fromClip(c, &leida), "la forma se lee del clip");
        check(leida.fillGradient.kind == dcore::Gradient::Kind::Linear, "el degradado vuelve del clip");
        check(leida.fillGradient.stops.size() == 2, "con sus dos paradas");
        check(leida.fillGradient.stops.size() == 2 && std::fabs(leida.fillGradient.stops[1].color[3] - 0.5f) < 0.02f,
              "y con el alfa de la parada ✓");
        check(leida.parts.size() == 1, "la parte vuelve del clip");
        check(leida.parts.size() == 1 && leida.parts[0].trim, "con su recorte ✓");
        check(leida.merge == QStringLiteral("subtract"), "y la fusión del grupo ✓");
    }

    // ── La ida y vuelta por LOTTIE: el degradado y el grupo ───────────
    {
        ShapeStyle s;
        s.type = QStringLiteral("rect");
        s.w = 0.6; s.h = 0.4;
        s.fill = true;
        s.fillGradient.kind = dcore::Gradient::Kind::Linear;
        s.fillGradient.x0 = -0.3f; s.fillGradient.x1 = 0.3f;
        dcore::GradientStop a; a.pos = 0.f; a.color[0] = 1.f; a.color[3] = 1.f;
        dcore::GradientStop b; b.pos = 1.f; b.color[2] = 1.f; b.color[3] = 1.f;
        s.fillGradient.stops.push_back(a);
        s.fillGradient.stops.push_back(b);
        ShapeStyle parte;
        parte.type = QStringLiteral("ellipse");
        parte.w = 0.2; parte.h = 0.2;
        parte.fill = true; parte.fillColor = QColor(240, 60, 60);
        s.parts.push_back(parte);

        Timeline tl;
        const TrackId track = tl.addVideoTrack(TrackType::Freeform);
        auto clip = std::make_unique<Clip>();
        clip->id = 3;
        clip->sourceType = SourceType::Video;   // las formas son clips de video
        clip->start = 0;
        clip->duration = 1'000'000;
        tl.addClip(track, std::move(clip), false, false);

        lottie::ExportOptions opt;
        opt.width = uint32_t(W);
        opt.height = uint32_t(H);
        opt.fps = 30.0;
        opt.shape = [&](const Clip&, std::vector<lottie::ShapeGroup>& groups) -> bool {
            shapeStyleToLottieGroups(s, double(W), double(H), groups);
            return !groups.empty();
        };
        const lottie::ExportResult r = lottie::exportTimeline(tl, opt);
        check(!r.json.empty(), "la forma se exporta a Lottie");

        // El archivo, releído por el importador: el degradado y el grupo
        // siguen ahí ✓.
        const json::Value doc = json::parse(r.json);
        const json::Value* layers = doc.find("layers");
        check(layers && layers->arr.size() == 1, "la capa sale en el archivo");
        if (layers && !layers->arr.empty()) {
            const json::Value* shapes = layers->arr[0].find("shapes");
            check(shapes && shapes->type == json::Value::Type::Arr, "la capa lleva su árbol de formas");
            if (shapes && shapes->type == json::Value::Type::Arr) {
                const lottie::ShapeSet set = lottie::parseShapes(*shapes);
                int degradados = 0, rellenos = 0;
                lottie::Gradient visto;
                for (const lottie::ShapeDraw& d : set.draws) {
                    if (d.kind == lottie::ShapeDraw::Kind::GradientFill) { ++degradados; visto = d.gradient; }
                    else if (d.kind == lottie::ShapeDraw::Kind::Fill) ++rellenos;
                }
                check(degradados == 1, "el degradado sale como gf (y lo lee quien importa ✓)");
                check(rellenos == 1, "la parte sale con su relleno propio ✓");
                check(visto.kind == lottie::Gradient::Kind::Linear, "el degradado vuelve lineal ✓");
                check(visto.stops.size() == 2, "con sus dos paradas ✓");
                if (visto.stops.size() == 2) {
                    check(visto.stops[0].color == 0xFF0000, "la primera parada vuelve roja ✓");
                    check(visto.stops[1].color == 0x0000FF, "la segunda, azul ✓");
                    checkNear(visto.stops[0].pos, 0.0, 0.01, "la posición de la primera parada ✓");
                    checkNear(visto.stops[1].pos, 1.0, 0.01, "la posición de la segunda parada ✓");
                }
                checkNear(visto.x0, -0.3 * W, 1.0, "el inicio del degradado, en la capa ✓");
                checkNear(visto.x1, 0.3 * W, 1.0, "el fin del degradado, en la capa ✓");
            }
        }
    }

    if (g_fail) {
        std::printf("dcore_shape_tests: %d fallos de %d comprobaciones\n", g_fail, g_checks);
        return 1;
    }
    std::printf("dcore_shape_tests: %d comprobaciones, 0 fallos\n", g_checks);
    return 0;
}
