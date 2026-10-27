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

static QPainterPath shapePath(const ShapeStyle& s, double cx, double cy, double unit) {
    const double W = s.w * unit, H = s.h * unit;
    QPainterPath p;
    const QString& t = s.type;
    if (t == QLatin1String("path")) {
        // El camino libre, en fracciones del lado corto y centrado: el mismo
        // espacio que el resto de las formas. Sin trazado, el triángulo.
        const dcore::Path& fp = s.path.vertices.size() >= 2 ? s.path : defaultFreePath();
        return painterPath(fp, cx, cy, unit);
    }
    if (t == QLatin1String("ellipse")) p.addEllipse(QPointF(cx, cy), W / 2, H / 2);
    else if (t == QLatin1String("line")) { p.moveTo(cx - W / 2, cy); p.lineTo(cx + W / 2, cy); }
    else if (t == QLatin1String("star") || t == QLatin1String("polygon")) {
        const bool star = t == QLatin1String("star");
        const int n = star ? s.points * 2 : s.points;
        for (int i = 0; i < n; ++i) {
            const double a = -M_PI / 2 + 2 * M_PI * i / n;
            const double r = star && (i % 2) ? s.inner : 1.0;
            const QPointF q(cx + std::cos(a) * W / 2 * r, cy + std::sin(a) * H / 2 * r);
            if (i == 0) p.moveTo(q); else p.lineTo(q);
        }
        p.closeSubpath();
    } else if (t == QLatin1String("arrow")) {
        const double head = std::min(H, W * 0.35);
        p.moveTo(cx - W / 2, cy);
        p.lineTo(cx + W / 2, cy);
        p.moveTo(cx + W / 2 - head, cy - head * 0.6);
        p.lineTo(cx + W / 2, cy);
        p.lineTo(cx + W / 2 - head, cy + head * 0.6);
    } else {                                                   // rect
        const double r = s.radius * std::min(W, H);
        // Sin esquinas redondeadas, un rectángulo de cuatro puntos exactos
        // (addRoundedRect con radio 0 mete curvas degeneradas, y al
        // convertirlo en camino libre salían puntos de más).
        if (r > 0.01) p.addRoundedRect(QRectF(cx - W / 2, cy - H / 2, W, H), r, r);
        else p.addRect(QRectF(cx - W / 2, cy - H / 2, W, H));
    }
    return p;
}

// La forma paramétrica, como camino libre con sus curvas. Los elementos de
// QPainterPath dan las tangentes exactas: el primer control es la salida del
// punto anterior y el segundo la entrada del siguiente.
bool ShapeStyle::toFreePath(dcore::Path* out) const {
    if (!out) return false;
    if (type == QLatin1String("path")) {
        *out = path.vertices.size() >= 2 ? path : defaultFreePath();
        return true;
    }
    const QPainterPath qp = shapePath(*this, 0, 0, 1.0);
    if (qp.isEmpty()) return false;
    // El primer subtrazado (la flecha tiene dos). Un subtrazado cerrado
    // repite el primer punto al final en la poligonización.
    const QList<QPolygonF> polys = qp.toSubpathPolygons();
    if (polys.isEmpty()) return false;
    const QPolygonF& first = polys.front();
    const bool closed = first.size() > 2 && first.front() == first.last();

    dcore::Path p;
    const int n = qp.elementCount();
    int i = 0;
    bool started = false;
    while (i < n) {
        const QPainterPath::Element e = qp.elementAt(i);
        switch (e.type) {
            case QPainterPath::MoveToElement:
                if (started) { i = n; break; }   // solo el primer subtrazado
                p.vertices.push_back({float(e.x), float(e.y), 0, 0, 0, 0, closed});
                started = true;
                ++i;
                break;
            case QPainterPath::LineToElement:
                p.vertices.push_back({float(e.x), float(e.y), 0, 0, 0, 0, false});
                ++i;
                break;
            case QPainterPath::CurveToElement: {
                if (i + 2 >= n || p.vertices.empty()) { i = n; break; }
                const QPainterPath::Element c1 = e;
                const QPainterPath::Element c2 = qp.elementAt(i + 1);
                const QPainterPath::Element end = qp.elementAt(i + 2);
                dcore::PathVertex& prev = p.vertices.back();
                prev.outX = float(c1.x - prev.x);
                prev.outY = float(c1.y - prev.y);
                p.vertices.push_back({float(end.x), float(end.y),
                                      float(c2.x - end.x), float(c2.y - end.y), 0, 0, false});
                i += 3;
                break;
            }
            default:   // CurveToData (ya consumido) o CloseSubpath
                ++i;
                break;
        }
    }
    if (p.vertices.size() < 2) return false;
    // Un subtrazado cerrado repite el primer punto al final. Se quita ese
    // duplicado, pero su tangente de entrada pasa al primer punto (es la que
    // curva el tramo de cierre).
    if (p.vertices.size() > 2) {
        const dcore::PathVertex& a = p.vertices.front();
        dcore::PathVertex& b = p.vertices.back();
        if (std::hypot(a.x - b.x, a.y - b.y) < 1e-4f) {
            p.vertices.front().inX = b.inX;
            p.vertices.front().inY = b.inY;
            p.vertices.pop_back();
        }
    }
    *out = std::move(p);
    return true;
}

// Tramo [a, b] (0..1 de la longitud) de un trazado, como Trim Paths.
static QPainterPath trimmed(const QPainterPath& full, double a, double b) {
    QPainterPath out;
    if (b <= a) return out;
    // cada subtrazado por separado (la flecha tiene dos)
    const QList<QPolygonF> polys = full.toSubpathPolygons();
    double total = 0;
    std::vector<double> lens;
    for (const auto& poly : polys) {
        double l = 0;
        for (int i = 1; i < poly.size(); ++i) l += std::hypot(poly[i].x() - poly[i - 1].x(), poly[i].y() - poly[i - 1].y());
        lens.push_back(l); total += l;
    }
    if (total <= 0) return out;
    const double from = a * total, to = b * total;
    double acc = 0;
    for (size_t pi = 0; pi < size_t(polys.size()); ++pi) {
        const QPolygonF& poly = polys[int(pi)];
        bool started = false;
        for (int i = 1; i < poly.size(); ++i) {
            const QPointF p0 = poly[i - 1], p1 = poly[i];
            const double seg = std::hypot(p1.x() - p0.x(), p1.y() - p0.y());
            const double s0 = acc, s1 = acc + seg;
            acc = s1;
            if (s1 < from || s0 > to || seg <= 0) { if (s0 > to) break; continue; }
            const double u0 = std::clamp((from - s0) / seg, 0.0, 1.0), u1 = std::clamp((to - s0) / seg, 0.0, 1.0);
            const QPointF q0 = p0 + (p1 - p0) * u0, q1 = p0 + (p1 - p0) * u1;
            if (!started) { out.moveTo(q0); started = true; }
            out.lineTo(q1);
        }
        (void)lens;
    }
    return out;
}

QPainterPath shapeOutline(const ShapeStyle& s, int w, int h, double cx, double cy) {
    if (w <= 0 || h <= 0) return {};
    if (cx < 0) cx = w / 2.0;
    if (cy < 0) cy = h / 2.0;
    return shapePath(s, cx, cy, std::min(w, h));
}

QRectF shapeBounds(const ShapeStyle& s, int w, int h) {
    const double unit = std::min(w, h);
    const QRectF r = shapePath(s, w / 2.0, h / 2.0, unit).boundingRect();
    return QRectF(r.x() / w, r.y() / h, r.width() / w, r.height() / h);
}

// Las PARTES del grupo: se dibujan ENCIMA de la forma principal, cada una con
// su estilo (y sus propias partes: el grupo es recursivo).
static void drawParts(QPainter& p, const ShapeStyle& s, double t, int w, int h, double unit, double k) {
    for (const ShapeStyle& part : s.parts) {
        // Cada parte es una forma completa: se dibuja con su propio trazo y
        // relleno, pero hereda la animación de entrada/salida del grupo.
        const double kk = unit / 1080.0;
        const QPainterPath pp = shapePath(part, w / 2.0, h / 2.0, unit);
        const bool isLine = part.type == QLatin1String("line") || part.type == QLatin1String("arrow");
        if (part.fill && !isLine) {
            p.setOpacity(1.0);
            p.setPen(Qt::NoPen);
            p.setBrush(part.fillColor);
            p.drawPath(pp);
        }
        const bool strokeOn = part.stroke || isLine;
        if (strokeOn) {
            const QColor c = part.stroke ? part.strokeColor : part.fillColor;
            p.setPen(QPen(c, std::max(1.0, part.strokeWidth * kk), Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            p.setBrush(Qt::NoBrush);
            p.drawPath(pp);
        }
        drawParts(p, part, t, w, h, unit, k);   // un grupo dentro del grupo
    }
}

bool shapeDependsOnTime(const ShapeStyle& s) {
    // renderShapeFrame solo usa t para «Dibujar trazo» de la forma principal;
    // las partes del grupo se dibujan igual en todo instante (drawParts).
    return s.draw != QLatin1String("none");
}

bool renderShapeFrame(const ShapeStyle& s, double t, int w, int h, uint8_t* rgba) {
    if (w <= 0 || h <= 0 || !rgba) return false;
    QImage img(rgba, w, h, w * 4, QImage::Format_RGBA8888_Premultiplied);
    img.fill(Qt::transparent);
    const double unit = std::min(w, h);
    const double k = unit / 1080.0;
    const QPainterPath path = shapePath(s, w / 2.0, h / 2.0, unit);
    const bool isLine = s.type == QLatin1String("line") || s.type == QLatin1String("arrow");

    // Dibujar trazo: el contorno avanza al entrar y se recoge al salir.
    double a = 0, b = 1, fillO = 1;
    if (s.draw != QLatin1String("none")) {
        auto easeIO = [](double f) { f = std::clamp(f, 0.0, 1.0); return f < 0.5 ? 4 * f * f * f : 1 - std::pow(-2 * f + 2, 3) / 2; };
        b = easeIO(t / s.drawIn);
        fillO = std::clamp((t - s.drawIn * 0.75) / std::max(0.05, s.drawIn * 0.4), 0.0, 1.0);
        if (s.draw == QLatin1String("inout")) {
            const double o = (t - (s.clipDur - s.drawOut)) / s.drawOut;
            if (o > 0) { a = easeIO(o); fillO = std::min(fillO, 1 - std::clamp(o * 2.5, 0.0, 1.0)); }
        }
    }
    // Recorte de trazados (como en After Effects): el rango va entre el
    // inicio y el fin (0..1 de la longitud) y gira alrededor del trazado con
    // el desplazamiento, en grados. El recorte afecta al TRAZO, no al
    // relleno (igual que en After Effects).
    double trimA = 0, trimB = 1;
    bool trimWrap = false;
    if (s.trim) {
        double a = std::clamp(s.trimStart, 0.0, 1.0);
        double b = std::clamp(s.trimEnd, 0.0, 1.0);
        if (b < a) std::swap(a, b);
        const double shift = std::fmod(s.trimOffset, 360.0) / 360.0;
        a += shift; b += shift;
        a -= std::floor(a); b -= std::floor(b);
        trimA = a; trimB = b;
        trimWrap = b < a;      // el rango da la vuelta: son dos trozos
    }

    QPainter p(&img);
    p.setRenderHint(QPainter::Antialiasing, true);
    if (s.fill && !isLine && fillO > 0) {
        p.setOpacity(fillO);
        p.setPen(Qt::NoPen);
        p.setBrush(s.fillColor);
        p.drawPath(path);
        p.setOpacity(1);
    }
    // contorno; las líneas y flechas siempre son trazo (con el color de relleno si no hay contorno)
    const bool strokeOn = s.stroke || isLine || (s.draw != QLatin1String("none")) || s.trim;
    if (strokeOn) {
        const QColor c = s.stroke ? s.strokeColor : s.fillColor;
        p.setPen(QPen(c, std::max(1.0, s.strokeWidth * k), Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.setBrush(Qt::NoBrush);
        if (s.trim) {
            // El recorte manda sobre el trazo: solo se ve la parte del
            // rango (en dos trozos si el rango da la vuelta).
            if (trimWrap) {
                p.drawPath(trimmed(path, trimA, 1.0));
                p.drawPath(trimmed(path, 0.0, trimB));
            } else {
                p.drawPath(trimmed(path, trimA, trimB));
            }
        } else if (s.stroke || isLine || fillO < 1 || a > 0) {
            // sin "Dibujar trazo" y con relleno, un contorno no pedido no se pinta
            p.drawPath(a <= 0 && b >= 1 ? path : trimmed(path, a, b));
        }
    }
    // Las partes del grupo, encima de la forma principal.
    drawParts(p, s, t, w, h, unit, k);
    p.end();
    return true;
}

} // namespace dcore::studio
