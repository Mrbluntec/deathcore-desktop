#include "shape_render.h"
#include "path_painter.h"
#include <QImage>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPainter>
#include <QPainterPath>
#include <QPolygonF>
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
    num("strokeWidth", s.strokeWidth, 0.5, 200); str("draw", s.draw); num("drawIn", s.drawIn, 0.05, 10); num("drawOut", s.drawOut, 0.05, 10);
    num("clipDur", s.clipDur, 0.05, 36000);
    bo("trim", s.trim); num("trimStart", s.trimStart, 0, 1); num("trimEnd", s.trimEnd, 0, 1);
    num("trimOffset", s.trimOffset, -360, 360);
    if (m.contains("path")) s.path = pathFromVariant(m.value("path"));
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

// Una forma (la principal o una parte del grupo) con su geometría y su
// estilo, lista para dibujar.
void collectDraws(const ShapeStyle& s, double t, double cx, double cy, double unit,
                  bool isPart, std::vector<dcore::ShapeDraw>* out) {
    const ShapeGeom g = shapeGeom(s, cx, cy, unit);
    const bool isLine = s.type == QLatin1String("line") || s.type == QLatin1String("arrow");
    const double k = unit / 1080.0;   // el grosor va sobre el lado corto de 1080 ✓

    // «Dibujar trazo»: el contorno avanza al entrar y se recoge al salir.
    // Las PARTES del grupo no lo hacen (igual que antes ✓).
    const DrawRange range = isPart ? DrawRange{} : drawRange(s, t);

    dcore::ShapeDraw d;
    // El relleno (no lo tienen la línea ni la flecha ✓).
    if (s.fill && !isLine && !g.fill.vertices.empty() && range.fillOpacity > 0) {
        d.fill = g.fill;
        d.fillColor[0] = float(s.fillColor.redF());
        d.fillColor[1] = float(s.fillColor.greenF());
        d.fillColor[2] = float(s.fillColor.blueF());
        d.fillColor[3] = float(s.fillColor.alphaF() * range.fillOpacity);
    }
    // El trazo: la línea y la flecha siempre lo tienen ✓.
    const bool strokeOn = s.stroke || isLine ||
                          (!isPart && (s.draw != QLatin1String("none") || s.trim));
    if (strokeOn) {
        std::vector<dcore::Path> strokes;
        if (isPart) {
            strokes = g.strokes;
        } else if (s.trim) {
            // El recorte manda sobre el trazo: solo se ve la parte del rango
            // (en dos trozos si el rango da la vuelta ✓).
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
        }
    }
    out->push_back(std::move(d));
    // Las PARTES del grupo, encima de la forma principal (la última, la de
    // delante ✓). El grupo es recursivo ✓.
    for (const ShapeStyle& part : s.parts)
        collectDraws(part, t, cx, cy, unit, true, out);
}

} // namespace

std::vector<dcore::ShapeDraw> shapeDraws(const ShapeStyle& s, double t, int w, int h) {
    std::vector<dcore::ShapeDraw> out;
    if (w <= 0 || h <= 0) return out;
    collectDraws(s, t, w / 2.0, h / 2.0, std::min(w, h), false, &out);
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
    // renderShapeFrame solo usa t para «Dibujar trazo» de la forma principal;
    // las partes del grupo se dibujan igual en todo instante (drawParts).
    return s.draw != QLatin1String("none");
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
            if (!d.fill.vertices.empty() && d.fillColor[3] > 0.f) {
                p.setOpacity(d.fillColor[3]);
                p.setPen(Qt::NoPen);
                p.setBrush(QColor::fromRgbF(d.fillColor[0], d.fillColor[1], d.fillColor[2]));
                p.drawPath(painterPath(d.fill));
                p.setOpacity(1.0);
            }
            if (!d.strokes.empty() && d.strokeColor[3] > 0.f && d.strokeWidth > 0.f) {
                p.setOpacity(d.strokeColor[3]);
                p.setBrush(Qt::NoBrush);
                p.setPen(QPen(QColor::fromRgbF(d.strokeColor[0], d.strokeColor[1], d.strokeColor[2]),
                              d.strokeWidth, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
                for (const dcore::Path& sp : d.strokes) p.drawPath(painterPath(sp));
                p.setOpacity(1.0);
            }
        }
    }
    return true;
}

} // namespace dcore::studio
