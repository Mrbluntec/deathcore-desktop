#include "shape_render.h"
#include <QImage>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPainter>
#include <QPainterPath>
#include <algorithm>
#include <cmath>

namespace dcore::studio {

static QString colorStr(const QColor& c) { return c.name(QColor::HexArgb); }

QVariantMap ShapeStyle::toMap() const {
    QVariantMap m{{"type", type}, {"w", w}, {"h", h}, {"radius", radius}, {"points", points}, {"inner", inner},
                  {"fill", fill}, {"fillColor", colorStr(fillColor)}, {"stroke", stroke}, {"strokeColor", colorStr(strokeColor)},
                  {"strokeWidth", strokeWidth}, {"draw", draw}, {"drawIn", drawIn}, {"drawOut", drawOut}, {"clipDur", clipDur},
                  {"trim", trim}, {"trimStart", trimStart}, {"trimEnd", trimEnd}, {"trimOffset", trimOffset}};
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
        p.addRoundedRect(QRectF(cx - W / 2, cy - H / 2, W, H), r, r);
    }
    return p;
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
    p.end();
    return true;
}

} // namespace dcore::studio
