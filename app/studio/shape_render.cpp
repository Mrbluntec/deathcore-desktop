#include "shape_render.h"
#include "path_painter.h"
#include <QImage>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLinearGradient>
#include <QPainter>
#include <QPainterPath>
#include <QPolygonF>
#include <QRadialGradient>
#include <algorithm>
#include <cmath>
#include <utility>

namespace dcore::studio {

static QString colorStr(const QColor& c) { return c.name(QColor::HexArgb); }

dcore::Path defaultFreePath() {
    dcore::Path p;
    p.vertices.push_back({0.0f, -0.18f, 0, 0, 0, 0, true});
    p.vertices.push_back({0.18f, 0.14f, 0, 0, 0, 0, false});
    p.vertices.push_back({-0.18f, 0.14f, 0, 0, 0, 0, false});
    return p;
}

bool ShapeStyle::movePart(int from, int to) {
    if (from < 0 || from >= int(parts.size())) return false;
    if (to < 0 || to >= int(parts.size())) return false;
    if (from == to) return false;
    ShapeStyle moved = parts[size_t(from)];
    parts.erase(parts.begin() + from);
    parts.insert(parts.begin() + to, moved);
    // La parte editada sigue siendo la misma (aunque cambie de sitio).
    if (partIndex == from) partIndex = to;
    else if (from < partIndex && to >= partIndex) --partIndex;
    else if (from > partIndex && to <= partIndex) ++partIndex;
    return true;
}

QVariantMap ShapeStyle::toMap() const {
    QVariantMap m{{"type", type}, {"w", w}, {"h", h}, {"radius", radius}, {"points", points}, {"inner", inner},
                  {"fill", fill}, {"fillColor", colorStr(fillColor)}, {"stroke", stroke}, {"strokeColor", colorStr(strokeColor)},
                  {"strokeWidth", strokeWidth}, {"draw", draw}, {"drawIn", drawIn}, {"drawOut", drawOut}, {"clipDur", clipDur},
                  {"trim", trim}, {"trimStart", trimStart}, {"trimEnd", trimEnd}, {"trimOffset", trimOffset},
                  {"path", pathToVariant(path)}};
    // El degradado del relleno y del trazo (solo si lo lleva: los archivos y
    // los estilos viejos, sin degradado, se leen y se escriben igual ✓).
    if (fillGradient.kind != dcore::Gradient::Kind::None)
        m.insert("fillGradient", gradientToVariant(fillGradient));
    if (strokeGradient.kind != dcore::Gradient::Kind::None)
        m.insert("strokeGradient", gradientToVariant(strokeGradient));
    // El booleano del grupo (solo si no es el de siempre ✓).
    if (merge != QLatin1String("none")) m.insert("merge", merge);
    // Estilo avanzado del trazo AE (solo si difiere de fábrica).
    if (strokeCap != QLatin1String("round")) m.insert("strokeCap", strokeCap);
    if (strokeJoin != QLatin1String("round")) m.insert("strokeJoin", strokeJoin);
    if (std::fabs(miterLimit - 4.0) > 1e-4) m.insert("miterLimit", miterLimit);
    if (dashLength > 0.0) m.insert("dashLength", dashLength);
    if (dashGap > 0.0) m.insert("dashGap", dashGap);
    if (dashOffset != 0.0) m.insert("dashOffset", dashOffset);
    if (taperStartLength > 0.0) m.insert("taperStartLength", taperStartLength);
    if (taperEndLength > 0.0) m.insert("taperEndLength", taperEndLength);
    if (taperStartWidth > 0.0) m.insert("taperStartWidth", taperStartWidth);
    if (taperEndWidth > 0.0) m.insert("taperEndWidth", taperEndWidth);
    if (waveAmount > 0.0) m.insert("waveAmount", waveAmount);
    if (std::fabs(waveLength - 60.0) > 1e-4) m.insert("waveLength", waveLength);
    if (wavePhase != 0.0) m.insert("wavePhase", wavePhase);
    // Las partes del grupo (vacío = la forma de arriba es la única).
    if (!parts.empty()) {
        QVariantList l;
        for (const ShapeStyle& p : parts) l << p.toMap();
        m.insert("parts", l);
        m.insert("partIndex", partIndex);
    }
    m.insert(anim.toMap());
    return m;
}

ShapeStyle ShapeStyle::fromMap(const QVariantMap& m) { return fromMap(m, ShapeStyle()); }

ShapeStyle ShapeStyle::fromMap(const QVariantMap& m, const ShapeStyle& b) {
    ShapeStyle s = b;
    auto str = [&](const char* k, QString& v) { if (m.contains(k)) v = m.value(k).toString(); };
    auto num = [&](const char* k, double& v, double lo, double hi) { if (m.contains(k)) v = std::clamp(m.value(k).toDouble(), lo, hi); };
    auto bo = [&](const char* k, bool& v) { if (m.contains(k)) v = m.value(k).toBool(); };
    auto col = [&](const char* k, QColor& v) { if (m.contains(k)) { QColor c(m.value(k).toString()); if (c.isValid()) v = c; } };
    str("type", s.type); num("w", s.w, 0.005, 4); num("h", s.h, 0.005, 4); num("radius", s.radius, 0, 0.5);
    if (m.contains("points")) s.points = std::clamp(m.value("points").toInt(), 3, 24);
    num("inner", s.inner, 0.05, 0.95);
    bo("fill", s.fill); col("fillColor", s.fillColor); bo("stroke", s.stroke); col("strokeColor", s.strokeColor);
    num("strokeWidth", s.strokeWidth, 0.5, 200);
    if (m.contains("strokeCap")) {
        const QString c = m.value("strokeCap").toString().toLower();
        s.strokeCap = (c == QLatin1String("butt") || c == QLatin1String("square")) ? c : QStringLiteral("round");
    }
    if (m.contains("strokeJoin")) {
        const QString j = m.value("strokeJoin").toString().toLower();
        s.strokeJoin = (j == QLatin1String("miter") || j == QLatin1String("bevel")) ? j : QStringLiteral("round");
    }
    num("miterLimit", s.miterLimit, 1, 50);
    num("dashLength", s.dashLength, 0, 500);
    num("dashGap", s.dashGap, 0, 500);
    num("dashOffset", s.dashOffset, -2000, 2000);
    num("taperStartLength", s.taperStartLength, 0, 100);
    num("taperEndLength", s.taperEndLength, 0, 100);
    num("taperStartWidth", s.taperStartWidth, 0, 100);
    num("taperEndWidth", s.taperEndWidth, 0, 100);
    num("waveAmount", s.waveAmount, 0, 100);
    num("waveLength", s.waveLength, 4, 1000);
    num("wavePhase", s.wavePhase, -3600, 3600);
    str("draw", s.draw); num("drawIn", s.drawIn, 0.05, 10); num("drawOut", s.drawOut, 0.05, 10);
    num("clipDur", s.clipDur, 0.05, 36000);
    bo("trim", s.trim); num("trimStart", s.trimStart, 0, 1); num("trimEnd", s.trimEnd, 0, 1);
    num("trimOffset", s.trimOffset, -360, 360);
    if (m.contains("path")) s.path = pathFromVariant(m.value("path"));
    // El degradado del relleno y del trazo (el tope de paradas lo pone el
    // lector: las que la GPU lleva ✓).
    if (m.contains("fillGradient")) s.fillGradient = gradientFromVariant(m.value("fillGradient"));
    if (m.contains("strokeGradient")) s.strokeGradient = gradientFromVariant(m.value("strokeGradient"));
    // El booleano del grupo: solo los que se dibujan (los demás valores, al
    // de siempre ✓).
    const QString mergeStr = m.value("merge").toString();
    s.merge = mergeStr == QLatin1String("subtract") || mergeStr == QLatin1String("intersect")
                  ? mergeStr : QStringLiteral("none");
    // Las partes del grupo (recursivo: una parte puede ser un grupo).
    if (m.contains("parts")) {
        s.parts.clear();
        for (const QVariant& v : m.value("parts").toList())
            s.parts.push_back(ShapeStyle::fromMap(v.toMap(), ShapeStyle()));
        s.partIndex = std::clamp(m.value("partIndex", -1).toInt(), -1, int(s.parts.size()) - 1);
    }
    s.anim = AnimSpec::fromMap(m, s.anim);
    return s;
}

std::string ShapeStyle::toClipString() const {
    return "shape:" + QJsonDocument(QJsonObject::fromVariantMap(toMap())).toJson(QJsonDocument::Compact).toStdString();
}

bool ShapeStyle::fromClip(const Clip& c, ShapeStyle* out) {
    const std::string& p = c.text.bitmapPath;
    if (p.rfind("shape:", 0) != 0) return false;
    const QJsonDocument d = QJsonDocument::fromJson(QByteArray::fromStdString(p.substr(6)));
    if (!d.isObject()) return false;
    if (out) *out = fromMap(d.object().toVariantMap());
    return true;
}

namespace {

// La geometría de una forma, en el espacio del lienzo (píxeles ✓):
// el camino con área (el relleno) y los subtrazados que se contornean (el
// trazo). La flecha tiene dos subtrazados y ninguno con área ✓.
struct ShapeGeom {
    dcore::Path fill;
    std::vector<dcore::Path> strokes;
};

// El camino libre (que vive en el centro, en fracciones del lado corto ✓)
//llevado al lienzo.
dcore::Path scaledPath(const dcore::Path& p, double cx, double cy, double unit) {
    dcore::Path out;
    out.vertices.reserve(p.vertices.size());
    for (const dcore::PathVertex& v : p.vertices) {
        dcore::PathVertex w;
        w.x = float(cx + v.x * unit);
        w.y = float(cy + v.y * unit);
        w.inX = float(v.inX * unit); w.inY = float(v.inY * unit);
        w.outX = float(v.outX * unit); w.outY = float(v.outY * unit);
        w.closed = v.closed;
        out.vertices.push_back(w);
    }
    return out;
}

// La geometría de una forma. Los caminos salen del núcleo ✓ (los mismos
// que usan las máscaras ✓): aquí solo se les da el tamaño y el sitio.
ShapeGeom shapeGeom(const ShapeStyle& s, double cx, double cy, double unit) {
    ShapeGeom g;
    const float W = float(s.w * unit), H = float(s.h * unit);
    if (s.type == QLatin1String("path")) {
        const dcore::Path& fp = s.path.vertices.size() >= 2 ? s.path : defaultFreePath();
        g.fill = scaledPath(fp, cx, cy, unit);
        g.strokes.push_back(g.fill);
    } else if (s.type == QLatin1String("ellipse")) {
        g.fill = dcore::ellipsePath(float(cx), float(cy), W, H);
        g.strokes.push_back(g.fill);
    } else if (s.type == QLatin1String("line")) {
        g.strokes.push_back(dcore::linePath(float(cx), float(cy), W));
    } else if (s.type == QLatin1String("star") || s.type == QLatin1String("polygon")) {
        g.fill = dcore::starPath(float(cx), float(cy), W, H, s.points,
                                 s.type == QLatin1String("star") ? float(s.inner) : 1.f);
        g.strokes.push_back(g.fill);
    } else if (s.type == QLatin1String("arrow")) {
        dcore::Path body, head;
        dcore::arrowPaths(float(cx), float(cy), W, H, &body, &head);
        g.strokes.push_back(body);
        g.strokes.push_back(head);
    } else {                                                   // rect
        g.fill = dcore::rectanglePath(float(cx), float(cy), W, H,
                                       float(s.radius * std::min(W, H)));
        g.strokes.push_back(g.fill);
    }
    return g;
}

// El «Dibujar trazo» de After Effects: el contorno avanza al entrar (y se
// recoge al salir, con el modo «inout»). Devuelve el tramo del trazo que se
// ve (0..1 de la longitud) y la opacidad del relleno.
struct DrawRange {
    double from = 0, to = 1;
    double fillOpacity = 1;
};

DrawRange drawRange(const ShapeStyle& s, double t) {
    DrawRange r;
    if (s.draw == QLatin1String("none")) return r;
    auto easeIO = [](double f) {
        f = std::clamp(f, 0.0, 1.0);
        return f < 0.5 ? 4 * f * f * f : 1 - std::pow(-2 * f + 2, 3) / 2;
    };
    r.to = easeIO(t / s.drawIn);
    r.fillOpacity = std::clamp((t - s.drawIn * 0.75) / std::max(0.05, s.drawIn * 0.4), 0.0, 1.0);
    if (s.draw == QLatin1String("inout")) {
        const double o = (t - (s.clipDur - s.drawOut)) / s.drawOut;
        if (o > 0) {
            r.from = easeIO(o);
            r.fillOpacity = std::min(r.fillOpacity, 1 - std::clamp(o * 2.5, 0.0, 1.0));
        }
    }
    return r;
}

// Recorta un camino por su longitud de arco (el núcleo lo sabe ✓): deja
// visible el tramo que va del `from`% al `to`%, desplazado `offsetDeg`
// grados alrededor del camino (el "escribir en" de After Effects ✓).
// El rango que da la vuelta son dos trozos ✓.
std::vector<dcore::Path> trimStroke(const dcore::Path& p, double from, double to, double offsetDeg) {
    std::vector<dcore::Path> out;
    for (const dcore::Path& piece : dcore::trimPath(p, from * 100.0, to * 100.0, offsetDeg))
        out.push_back(piece);
    return out;
}

// El degradado del estilo, llevado al LIENZO (los puntos, como los caminos ✓)
// y con las paradas ORDENADAS por posición (el shader busca el tramo ✓ y la
// CPU las quiere crecientes ✓). El alfa del DRAW va aparte (el del color
// plano ✓: la GPU lo multiplica al degradado entero ✓; la CPU, con la
// opacidad del pincel ✓).
dcore::Gradient canvasGradient(const dcore::Gradient& gg, double cx, double cy, double unit) {
    dcore::Gradient out = gg;
    out.x0 = float(cx + gg.x0 * unit);
    out.y0 = float(cy + gg.y0 * unit);
    out.x1 = float(cx + gg.x1 * unit);
    out.y1 = float(cy + gg.y1 * unit);
    // Las paradas, ordenadas: son cuatro o menos, inserción directa ✓.
    for (size_t i = 1; i < out.stops.size(); ++i) {
        const dcore::GradientStop st = out.stops[i];
        size_t j = i;
        while (j > 0 && out.stops[j - 1].pos > st.pos) { out.stops[j] = out.stops[j - 1]; --j; }
        out.stops[j] = st;
    }
    return out;
}

// El pincel de un degradado (el de la CPU, el plan B ✓). El radio del radial
// es la DISTANCIA p0→p1 ✓ (el mismo cálculo que el shader ✓: la GPU y esta
// CPU salen iguales ✓).
QBrush gradientBrush(const dcore::Gradient& g) {
    QGradient* qg = g.kind == dcore::Gradient::Kind::Radial
        ? static_cast<QGradient*>(new QRadialGradient(QPointF(g.x0, g.y0),
                                 std::max(0.75, std::hypot(double(g.x1 - g.x0), double(g.y1 - g.y0)))))
        : static_cast<QGradient*>(new QLinearGradient(QPointF(g.x0, g.y0), QPointF(g.x1, g.y1)));
    for (const dcore::GradientStop& st : g.stops)
        qg->setColorAt(std::clamp(st.pos, 0.f, 1.f),
                       QColor::fromRgbF(double(st.color[0]), double(st.color[1]),
                                        double(st.color[2]), double(st.color[3])));
    QBrush b(*qg);
    delete qg;
    return b;
}

// Una forma (la principal o una parte del grupo) con su geometría y su
// estilo, lista para dibujar.
//
// `fillMerge` dice cómo se compone EL RELLENO de este nodo con lo dibujado
// ANTES en su grupo: lo pone el grupo padre con su `merge` ✓ (la raíz sale
// encima de siempre ✓). El TRAZO siempre va encima ✓ y cada nodo lleva el
// suyo: «Dibujar trazo» y el recorte de trazados ya son DE CADA PARTE ✓ (el
// "tm" de Lottie es un modificador del grupo al que pertenece ✓).
void collectDraws(const ShapeStyle& s, double t, double cx, double cy, double unit,
                  dcore::DrawMerge fillMerge, bool soloTrazo,
                  std::vector<dcore::ShapeDraw>* out) {
    const ShapeGeom g = shapeGeom(s, cx, cy, unit);
    const bool isLine = s.type == QLatin1String("line") || s.type == QLatin1String("arrow");
    const double k = unit / 1080.0;   // el grosor va sobre el lado corto de 1080 ✓

    // «Dibujar trazo»: el contorno avanza al entrar y se recoge al salir ✓
    // (cada parte lleva el suyo ✓).
    const DrawRange range = drawRange(s, t);

    // ── El booleano del grupo (fusión por sub-grupo ✓) ────────────────
    // Con `merge` en "subtract", el relleno de CADA parte BORRA lo dibujado
    // antes de ella (la resta ✓: el agujero ✓). Con "intersect", lo que
    // queda es el SOLAPE del nodo con las partes ✓ — ese se calcula con la
    // geometría, más abajo ✓ (el pintor no puede acotar lo ya pintado ✓).
    // El trazo de cada parte sigue pintándose encima, con su propio
    // recorte ✓.
    const dcore::DrawMerge partMerge =
        (!s.parts.empty() && s.merge == QLatin1String("subtract"))
            ? dcore::DrawMerge::Erase : dcore::DrawMerge::Over;

    // El grupo con INTERSECCIÓN: lo que queda es el SOLAPE del nodo con cada
    // parte que rellena ✓. Se calcula AQUÍ, con la geometría ✓: el pintor no
    // puede acotar lo ya pintado (no hay ese modo ✓) y así la GPU y la CPU
    // pintan EXACTAMENTE lo mismo ✓ (y el color es el del grupo ✓, como en
    // Lottie ✓).
    std::vector<dcore::Path> rellenos;
    if (!soloTrazo && s.fill && !isLine && !g.fill.vertices.empty() && range.fillOpacity > 0) {
        if (s.merge == QLatin1String("intersect") && !s.parts.empty()) {
            QPainterPath area = painterPath(g.fill);
            for (const ShapeStyle& part : s.parts) {
                if (!part.fill) continue;
                const ShapeGeom pg = shapeGeom(part, cx, cy, unit);
                if (pg.fill.vertices.empty()) continue;
                area = area.intersected(painterPath(pg.fill));
            }
            rellenos = pathsFromPainterPath(area);
        } else {
            rellenos.push_back(g.fill);
        }
    }

    dcore::ShapeDraw d;
    d.mergeOp = fillMerge;
    if (!rellenos.empty()) {
        d.fill = rellenos.front();
        d.fillColor[0] = float(s.fillColor.redF());
        d.fillColor[1] = float(s.fillColor.greenF());
        d.fillColor[2] = float(s.fillColor.blueF());
        d.fillColor[3] = float(s.fillColor.alphaF() * range.fillOpacity);
        // El DEGRADADO del relleno, si lo lleva (sustituye al color plano ✓;
        // los puntos al lienzo ✓ y las paradas ordenadas ✓).
        if (s.fillGradient.kind != dcore::Gradient::Kind::None) {
            d.fillGrad = canvasGradient(s.fillGradient, cx, cy, unit);
            if (d.fillGrad.stops.empty()) d.fillGrad.kind = dcore::Gradient::Kind::None;
        }
    }
    // El trazo: la línea y la flecha siempre lo tienen ✓.
    const bool strokeOn = s.stroke || isLine ||
                          s.draw != QLatin1String("none") || s.trim;
    if (strokeOn) {
        std::vector<dcore::Path> strokes;
        if (s.trim) {
            // El recorte manda sobre el trazo: solo se ve la parte del rango
            // (en dos trozos si el rango da la vuelta ✓). DE ESTE NODO ✓.
            double a = std::clamp(s.trimStart, 0.0, 1.0);
            double b = std::clamp(s.trimEnd, 0.0, 1.0);
            if (b < a) std::swap(a, b);
            for (const dcore::Path& p : g.strokes) {
                const std::vector<dcore::Path> pieces = trimStroke(p, a, b, s.trimOffset);
                strokes.insert(strokes.end(), pieces.begin(), pieces.end());
            }
        } else if (s.draw != QLatin1String("none")) {
            // El trazo se dibuja a medida que avanza (o se recoge ✓).
            if (range.to > range.from) {
                for (const dcore::Path& p : g.strokes) {
                    const std::vector<dcore::Path> pieces = trimStroke(p, range.from, range.to, 0.0);
                    strokes.insert(strokes.end(), pieces.begin(), pieces.end());
                }
            }
        } else {
            strokes = g.strokes;
        }
        if (!strokes.empty()) {
            d.strokes = std::move(strokes);
            const QColor c = s.stroke ? s.strokeColor : s.fillColor;
            d.strokeColor[0] = float(c.redF());
            d.strokeColor[1] = float(c.greenF());
            d.strokeColor[2] = float(c.blueF());
            d.strokeColor[3] = float(c.alphaF());
            d.strokeWidth = float(std::max(1.0, s.strokeWidth * k));
            d.strokeStyle.cap = s.strokeCap == QLatin1String("butt") ? dcore::StrokeOptions::Cap::Butt
                              : s.strokeCap == QLatin1String("square") ? dcore::StrokeOptions::Cap::Square
                              : dcore::StrokeOptions::Cap::Round;
            d.strokeStyle.join = s.strokeJoin == QLatin1String("miter") ? dcore::StrokeOptions::Join::Miter
                               : s.strokeJoin == QLatin1String("bevel") ? dcore::StrokeOptions::Join::Bevel
                               : dcore::StrokeOptions::Join::Round;
            d.strokeStyle.miterLimit = float(s.miterLimit);
            d.strokeStyle.dashLength = float(s.dashLength * k);
            d.strokeStyle.dashGap = float(s.dashGap * k);
            d.strokeStyle.dashOffset = float(s.dashOffset * k);
            d.strokeStyle.taperStartLength = float(s.taperStartLength);
            d.strokeStyle.taperEndLength = float(s.taperEndLength);
            d.strokeStyle.taperStartWidth = float(s.taperStartWidth);
            d.strokeStyle.taperEndWidth = float(s.taperEndWidth);
            d.strokeStyle.waveAmount = float(s.waveAmount);
            d.strokeStyle.waveLength = float(s.waveLength * k);
            d.strokeStyle.wavePhase = float(s.wavePhase);
            // El DEGRADADO del trazo, si lleva el suyo (solo con un trazo
            // propio: el degradado va con el estilo del trazo ✓).
            if (s.stroke && s.strokeGradient.kind != dcore::Gradient::Kind::None) {
                d.strokeGrad = canvasGradient(s.strokeGradient, cx, cy, unit);
                if (d.strokeGrad.stops.empty()) d.strokeGrad.kind = dcore::Gradient::Kind::None;
            }
        }
    }
    if (rellenos.size() <= 1) {
        out->push_back(std::move(d));
    } else {
        // Varias piezas (el corte de una intersección ✓): un draw por pieza ✓
        // (el trazo, solo en la primera ✓).
        for (size_t i = 0; i < rellenos.size(); ++i) {
            dcore::ShapeDraw pieza = d;
            pieza.fill = rellenos[i];
            if (i > 0) { pieza.strokes.clear(); pieza.strokeColor[3] = 0.f; }
            out->push_back(std::move(pieza));
        }
    }
    // Las PARTES del grupo, encima de la forma principal (la última, la de
    // delante ✓), CADA UNA con el booleano que las toca ✓. El grupo es
    // recursivo ✓. En un grupo que INTERSECTA, el relleno de las partes es un
    // operando (su área ya está en el recorte ✓): de ellas solo sale su
    // trazo ✓.
    const bool interseccion = s.merge == QLatin1String("intersect") && !s.parts.empty();
    for (const ShapeStyle& part : s.parts)
        collectDraws(part, t, cx, cy, unit, interseccion ? dcore::DrawMerge::Over : partMerge,
                     interseccion, out);
}

} // namespace

std::vector<dcore::ShapeDraw> shapeDraws(const ShapeStyle& s, double t, int w, int h) {
    std::vector<dcore::ShapeDraw> out;
    if (w <= 0 || h <= 0) return out;
    collectDraws(s, t, w / 2.0, h / 2.0, std::min(w, h), dcore::DrawMerge::Over, false, &out);
    return out;
}

// La forma paramétrica, como camino libre con sus curvas.
bool ShapeStyle::toFreePath(dcore::Path* out) const {
    if (!out) return false;
    if (type == QLatin1String("path")) {
        *out = path.vertices.size() >= 2 ? path : defaultFreePath();
        return true;
    }
    // La geometría con el tamaño en fracciones del lado corto (unidad 1) y
    // centrada en el ORIGEN ✓ (así la guarda el camino libre ✓).
    const ShapeGeom g = shapeGeom(*this, 0.0, 0.0, 1.0);
    if (!g.fill.vertices.empty()) { *out = g.fill; return true; }
    if (!g.strokes.empty()) { *out = g.strokes.front(); return true; }
    return false;
}

QPainterPath shapeOutline(const ShapeStyle& s, int w, int h, double cx, double cy) {
    if (w <= 0 || h <= 0) return {};
    if (cx < 0) cx = w / 2.0;
    if (cy < 0) cy = h / 2.0;
    const ShapeGeom g = shapeGeom(s, cx, cy, std::min(w, h));
    QPainterPath out;
    // La geometría de la forma: el camino con área (o, si no lo tiene, los
    // subtrazados que se contornean: los de la flecha ✓).
    if (!g.fill.vertices.empty()) {
        out.addPath(painterPath(g.fill));
    } else {
        for (const dcore::Path& p : g.strokes) out.addPath(painterPath(p));
    }
    return out;
}

QRectF shapeBounds(const ShapeStyle& s, int w, int h) {
    if (w <= 0 || h <= 0) return {};
    const ShapeGeom g = shapeGeom(s, w / 2.0, h / 2.0, std::min(w, h));
    // La caja de la CURVA (no la de los vértices ✓): la polilínea descompuesta
    // la acota bien (el error es el de la tolerancia ✓).
    double x0 = 1e30, y0 = 1e30, x1 = -1e30, y1 = -1e30;
    auto add = [&](const dcore::Path& p) {
        for (const dcore::PathPoint& q : dcore::tessellate(p, 0.5f)) {
            x0 = std::min(x0, double(q.x)); y0 = std::min(y0, double(q.y));
            x1 = std::max(x1, double(q.x)); y1 = std::max(y1, double(q.y));
        }
    };
    add(g.fill);
    for (const dcore::Path& p : g.strokes) add(p);
    if (x0 > x1) return {};
    return QRectF(x0 / w, y0 / h, (x1 - x0) / w, (y1 - y0) / h);
}

bool shapeDependsOnTime(const ShapeStyle& s) {
    // renderShapeFrame usa t para «Dibujar trazo» — ahora DE CADA PARTE ✓ —,
    // así que la mirada es recursiva (un grupo con una parte que entra
    // animada depende del tiempo ✓).
    if (s.draw != QLatin1String("none")) return true;
    for (const ShapeStyle& part : s.parts)
        if (shapeDependsOnTime(part)) return true;
    return false;
}

bool renderShapeFrame(const ShapeStyle& s, double t, int w, int h, uint8_t* rgba) {
    if (w <= 0 || h <= 0 || !rgba) return false;
    const std::vector<dcore::ShapeDraw> draws = shapeDraws(s, t, w, h);
    QImage img(rgba, w, h, w * 4, QImage::Format_RGBA8888_Premultiplied);
    img.fill(Qt::transparent);
    {
        QPainter p(&img);
        p.setRenderHint(QPainter::Antialiasing, true);
        for (const dcore::ShapeDraw& d : draws) {
            // La composición del RELLENO con lo que hay (el booleano del
            // grupo ✓): borrar o dejar solo el solape. El trazo siempre va
            // encima ✓.
            // La intersección llega ya recortada (la geometría ✓); aquí solo
            // está el borrado ✓ (DestinationOut = el destino donde NO se
            // solapa el fuente ✓, que es justo la resta ✓).
            const QPainter::CompositionMode fillComp =
                d.mergeOp == dcore::DrawMerge::Erase ? QPainter::CompositionMode_DestinationOut
              : QPainter::CompositionMode_SourceOver;
            if (!d.fill.vertices.empty() && d.fillColor[3] > 0.f) {
                p.setCompositionMode(fillComp);
                p.setOpacity(d.fillColor[3]);
                p.setPen(Qt::NoPen);
                if (d.fillGrad.kind != dcore::Gradient::Kind::None && !d.fillGrad.stops.empty())
                    p.setBrush(gradientBrush(d.fillGrad));
                else
                    p.setBrush(QColor::fromRgbF(d.fillColor[0], d.fillColor[1], d.fillColor[2]));
                p.drawPath(painterPath(d.fill));
                p.setOpacity(1.0);
            }
            p.setCompositionMode(QPainter::CompositionMode_SourceOver);
            if (!d.strokes.empty() && d.strokeColor[3] > 0.f && d.strokeWidth > 0.f) {
                p.setOpacity(d.strokeColor[3]);
                const bool useTriStroke = d.strokeStyle.taperStartLength > 0.01f ||
                                          d.strokeStyle.taperEndLength > 0.01f ||
                                          d.strokeStyle.waveAmount > 0.01f;
                const QBrush strokeBrush = (d.strokeGrad.kind != dcore::Gradient::Kind::None && !d.strokeGrad.stops.empty())
                    ? gradientBrush(d.strokeGrad)
                    : QBrush(QColor::fromRgbF(d.strokeColor[0], d.strokeColor[1], d.strokeColor[2]));
                if (useTriStroke) {
                    p.setPen(Qt::NoPen);
                    p.setBrush(strokeBrush);
                    for (const dcore::Path& sp : d.strokes) {
                        for (const dcore::PathTriangle& tri : dcore::strokeTriangles(sp, d.strokeWidth, 0.25f, d.strokeStyle)) {
                            QPolygonF poly;
                            poly << QPointF(tri.a.x, tri.a.y) << QPointF(tri.b.x, tri.b.y) << QPointF(tri.c.x, tri.c.y);
                            p.drawPolygon(poly);
                        }
                    }
                } else {
                    p.setBrush(Qt::NoBrush);
                    const Qt::PenCapStyle cap = d.strokeStyle.cap == dcore::StrokeOptions::Cap::Butt ? Qt::FlatCap
                                              : d.strokeStyle.cap == dcore::StrokeOptions::Cap::Square ? Qt::SquareCap
                                              : Qt::RoundCap;
                    const Qt::PenJoinStyle join = d.strokeStyle.join == dcore::StrokeOptions::Join::Bevel ? Qt::BevelJoin
                                                : d.strokeStyle.join == dcore::StrokeOptions::Join::Miter ? Qt::MiterJoin
                                                : Qt::RoundJoin;
                    QPen pen(strokeBrush, d.strokeWidth, Qt::SolidLine, cap, join);
                    pen.setMiterLimit(d.strokeStyle.miterLimit);
                    if (d.strokeStyle.dashLength > 0.25f) {
                        const double dl = std::max(0.5, double(d.strokeStyle.dashLength) / d.strokeWidth);
                        const double dg = std::max(0.5, (d.strokeStyle.dashGap > 0.25f ? double(d.strokeStyle.dashGap) : double(d.strokeStyle.dashLength)) / d.strokeWidth);
                        pen.setDashPattern({dl, dg});
                        pen.setDashOffset(double(d.strokeStyle.dashOffset) / d.strokeWidth);
                    }
                    p.setPen(pen);
                    for (const dcore::Path& sp : d.strokes) p.drawPath(painterPath(sp));
                }
                p.setOpacity(1.0);
            }
        }
    }
    return true;
}

// ── La exportación a Lottie (el grupo entero, como vectores ✓) ─────────

// El camino del núcleo, como el trazado de Lottie (los mismos campos, en el
// mismo orden ✓).
static lottie::ShapePath lottieFromDcore(const dcore::Path& p) {
    lottie::ShapePath out;
    out.vertices.reserve(p.vertices.size());
    for (const dcore::PathVertex& v : p.vertices)
        out.vertices.push_back({v.x, v.y, v.inX, v.inY, v.outX, v.outY, v.closed});
    return out;
}

// El degradado del núcleo, como el de Lottie. Los puntos, ESCALADOS al
// espacio de la capa (el mismo unit que las geometrías ✓ — el origen va en
// (0,0): la posición la pone la transformada de la capa ✓). El radio del
// radial se escribe HORIZONTAL (p1 a la derecha de p0, con la DISTANCIA
// p0→p1 ✓): así los dos convenios del radio (distancia y |x1−x0|) leen y
// escriben lo mismo ✓.
static lottie::Gradient lottieGradientOf(const dcore::Gradient& g, double unit) {
    lottie::Gradient out;
    out.kind = g.kind == dcore::Gradient::Kind::Radial
                   ? lottie::Gradient::Kind::Radial : lottie::Gradient::Kind::Linear;
    out.opacity = 1.f;
    out.x0 = float(g.x0 * unit); out.y0 = float(g.y0 * unit);
    out.x1 = float(g.x1 * unit); out.y1 = float(g.y1 * unit);
    if (out.kind == lottie::Gradient::Kind::Radial) {
        const double r = std::hypot(double(g.x1 - g.x0), double(g.y1 - g.y0)) * unit;
        out.x1 = float(out.x0 + r);
        out.y1 = out.y0;
    }
    out.stops.reserve(g.stops.size());
    const auto byte = [](float v) {
        return uint32_t(std::clamp(v, 0.f, 1.f) * 255.f + 0.5f);
    };
    for (const dcore::GradientStop& st : g.stops)
        out.stops.push_back({st.pos,
                             uint32_t((byte(st.color[0]) << 16) | (byte(st.color[1]) << 8) | byte(st.color[2])),
                             st.color[3]});
    return out;
}

namespace {

// El color RGB de Lottie (0xRRGGBB ✓).
uint32_t lottieRgbOf(const QColor& c) {
    return uint32_t((c.red() << 16) | (c.green() << 8) | c.blue());
}

} // namespace

// El recorte "tm" de un nodo, aplicado a la GEOMETRÍA de su trazo (el
// archivo sale ya recortado: quien importa no tiene que volver a recortar
// ✓). El relleno NO se recorta ✓ (como en After Effects ✓).
static std::vector<lottie::ShapePath> shapeLottieStrokesOf(const ShapeStyle& s, const ShapeGeom& g, bool isLine) {
    std::vector<lottie::ShapePath> strokes;
    if (!(s.stroke || isLine)) return strokes;
    if (s.trim) {
        double a = std::clamp(s.trimStart, 0.0, 1.0);
        double b = std::clamp(s.trimEnd, 0.0, 1.0);
        if (b < a) std::swap(a, b);
        for (const dcore::Path& p : g.strokes)
            for (const dcore::Path& piece : dcore::trimPath(p, a * 100.0, b * 100.0, s.trimOffset))
                strokes.push_back(lottieFromDcore(piece));
    } else {
        for (const dcore::Path& p : g.strokes) strokes.push_back(lottieFromDcore(p));
    }
    return strokes;
}

namespace {

// El RElleno del nodo como draw de Lottie (el color, o el degradado ✓).
lottie::ShapeDraw lottieFillOf(const ShapeStyle& s, const dcore::Path& fill, double unit) {
    lottie::ShapeDraw d;
    d.kind = lottie::ShapeDraw::Kind::Fill;
    d.path = lottieFromDcore(fill);
    d.color = lottieRgbOf(s.fillColor);
    d.opacity = float(s.fillColor.alphaF());
    if (s.fillGradient.kind != dcore::Gradient::Kind::None) {
        d.kind = lottie::ShapeDraw::Kind::GradientFill;
        d.gradient = lottieGradientOf(s.fillGradient, unit);
        d.opacity = 1.f;   // el alfa del degradado viaja en sus paradas ✓
    }
    return d;
}

// El nodo (y sus PARTES, debajo de él ✓) como grupo de Lottie (el "gr" ✓):
// su recorte va aplicado a su trazo ✓, su estilo (relleno con su degradado ✓
// y trazo con el suyo ✓), su trazado y los grupos de sus partes ✓ — y, si el
// grupo lleva fusión, SU "mm" con los operandos (los caminos de relleno del
// propio nodo y de las partes que pintan relleno ✓), con el estilo del propio
// nodo ✓, tal como lo lee el importador (el modificador, el estilo y después
// los trazados ✓).
//
// Con `operador`, el relleno del nodo ya está DENTRO de la fusión de su
// padre: de este grupo solo salen su trazo y sus grupos ✓.
void shapeLottieGroup(const ShapeStyle& s, double unit, bool operador, lottie::ShapeGroup& gr) {
    const ShapeGeom g = shapeGeom(s, 0.0, 0.0, unit);
    const bool isLine = s.type == QLatin1String("line") || s.type == QLatin1String("arrow");
    const float strokeWidth = float(s.strokeWidth * unit / 1080.0);  // sobre 1080 ✓
    const bool merged = !operador && !s.parts.empty() && s.merge != QLatin1String("none");

    // ── La FUSIÓN del grupo (el "mm" ✓) o el relleno del nodo ✓.
    if (!operador) {
        const bool rootFills = s.fill && !isLine && !g.fill.vertices.empty();
        if (merged) {
            std::vector<lottie::ShapePath> operands;
            if (rootFills) operands.push_back(lottieFromDcore(g.fill));
            for (const ShapeStyle& part : s.parts) {
                const ShapeGeom pg = shapeGeom(part, 0.0, 0.0, unit);
                if (!part.fill || pg.fill.vertices.empty()) continue;
                operands.push_back(lottieFromDcore(pg.fill));
            }
            // Con dos operandos o más, la fusión (el resultado lleva el estilo
            // del propio nodo ✓). Con menos, no hay booleano que escribir: el
            // relleno del nodo sale solo ✓.
            if (operands.size() >= 2) {
                lottie::ShapeDraw m;
                m.kind = lottie::ShapeDraw::Kind::Merge;
                m.mergeOp = s.merge == QLatin1String("subtract")
                                ? lottie::ShapeDraw::MergeOp::Subtract
                                : lottie::ShapeDraw::MergeOp::Intersect;
                m.operands = std::move(operands);
                m.hasFill = rootFills;
                if (rootFills) {
                    m.fillColor = lottieRgbOf(s.fillColor);
                    m.fillOpacity = float(s.fillColor.alphaF());
                    m.hasGradient = s.fillGradient.kind != dcore::Gradient::Kind::None;
                    if (m.hasGradient) m.gradient = lottieGradientOf(s.fillGradient, unit);
                }
                gr.draws.push_back(std::move(m));
            } else if (rootFills) {
                gr.draws.push_back(lottieFillOf(s, g.fill, unit));
            }
        } else if (rootFills) {
            gr.draws.push_back(lottieFillOf(s, g.fill, unit));
        }
    }

    // ── El TRAZO del nodo (la línea y la flecha lo llevan SIEMPRE ✓): con su
    // recorte ya aplicado a la geometría ✓.
    const std::vector<lottie::ShapePath> strokes = shapeLottieStrokesOf(s, g, isLine);
    if (!strokes.empty()) {
        const QColor c = s.stroke ? s.strokeColor : s.fillColor;
        const bool grad = s.stroke && s.strokeGradient.kind != dcore::Gradient::Kind::None;
        for (const lottie::ShapePath& p : strokes) {
            lottie::ShapeDraw d;
            d.kind = grad ? lottie::ShapeDraw::Kind::GradientStroke : lottie::ShapeDraw::Kind::Stroke;
            d.path = p;
            d.color = lottieRgbOf(c);
            d.opacity = grad ? 1.f : float(c.alphaF());
            d.strokeWidth = strokeWidth;
            if (grad) d.gradient = lottieGradientOf(s.strokeGradient, unit);
            gr.draws.push_back(std::move(d));
        }
    }

    // ── Las PARTES del grupo, debajo (los hijos ✓, cada una con su grupo y
    // su estilo ✓). Bajo una fusión, la parte que pinta relleno es el
    // OPERANDO: su grupo solo lleva su trazo y sus grupos ✓.
    for (const ShapeStyle& part : s.parts) {
        const ShapeGeom pg = shapeGeom(part, 0.0, 0.0, unit);
        const bool dentroFusion = merged && part.fill && !pg.fill.vertices.empty();
        lottie::ShapeGroup hijo;
        shapeLottieGroup(part, unit, dentroFusion, hijo);
        gr.children.push_back(std::move(hijo));
    }
}

} // namespace

// La forma del editor (el grupo entero ✓) como los grupos de Lottie: la
// capa sale como un grupo con el propio nodo y los de sus partes ✓.
void shapeStyleToLottieGroups(const ShapeStyle& s, double w, double h,
                              std::vector<dcore::lottie::ShapeGroup>& groups) {
    groups.clear();
    if (w <= 0 || h <= 0) return;
    lottie::ShapeGroup root;
    shapeLottieGroup(s, std::min(w, h), false, root);
    groups.push_back(std::move(root));
}

} // namespace dcore::studio
