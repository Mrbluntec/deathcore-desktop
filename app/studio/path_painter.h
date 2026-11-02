#pragma once
// ESCRITORIO · Estudio: el camino del núcleo (core/graphics/path.h) como lo
// entiende QPainter. Lo usan las máscaras y las formas de camino libre: una
// sola conversión, no dos verdades.
#include "../../core/graphics/path.h"
#include "../../core/graphics/shape.h"
#include <QColor>
#include <QPainterPath>
#include <QVariantList>
#include <QVariantMap>
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <vector>

namespace dcore::studio {

// Un punto del camino como mapa (el formato que viaja a QML y al .dcproj:
// una lista de listas se aplana en QML, así que cada punto va en su mapa).
inline QVariantList pathToVariant(const dcore::Path& p) {
    QVariantList out;
    out.reserve(int(p.vertices.size()));
    for (const dcore::PathVertex& v : p.vertices)
        out << QVariantMap{{"x", double(v.x)}, {"y", double(v.y)},
                           {"inX", double(v.inX)}, {"inY", double(v.inY)},
                           {"outX", double(v.outX)}, {"outY", double(v.outY)},
                           {"closed", v.closed}};
    return out;
}

inline dcore::Path pathFromVariant(const QVariant& value) {
    dcore::Path p;
    const QVariantList list = value.toList();
    p.vertices.reserve(size_t(list.size()));
    for (const QVariant& item : list) {
        const QVariantMap m = item.toMap();
        dcore::PathVertex v;
        v.x = float(m.value("x").toDouble());
        v.y = float(m.value("y").toDouble());
        v.inX = float(m.value("inX").toDouble());
        v.inY = float(m.value("inY").toDouble());
        v.outX = float(m.value("outX").toDouble());
        v.outY = float(m.value("outY").toDouble());
        v.closed = m.value("closed").toBool();
        p.vertices.push_back(v);
    }
    return p;
}

// El camino del núcleo, desplazado al origen (ox, oy) y escalado. Las
// tangentes se escalan con los puntos (son relativas al punto).
//
// Un camino CERRADO se cierra con su propio tramo (con sus tangentes ✓): el
// cierre es una curva, no una recta (si no, la elipse salía con un lado
// recto ✗).
inline QPainterPath painterPath(const dcore::Path& p, double ox = 0.0, double oy = 0.0, double scale = 1.0) {
    QPainterPath qp;
    if (p.vertices.size() < 2) return qp;
    const auto& v = p.vertices;
    qp.moveTo(ox + v[0].x * scale, oy + v[0].y * scale);
    for (size_t i = 1; i < v.size(); ++i) {
        const auto& a = v[i - 1];
        const auto& b = v[i];
        qp.cubicTo(ox + (a.x + a.outX) * scale, oy + (a.y + a.outY) * scale,
                   ox + (b.x + b.inX) * scale, oy + (b.y + b.inY) * scale,
                   ox + b.x * scale, oy + b.y * scale);
    }
    if (v[0].closed) {
        const auto& a = v.back();
        const auto& b = v.front();
        qp.cubicTo(ox + (a.x + a.outX) * scale, oy + (a.y + a.outY) * scale,
                   ox + (b.x + b.inX) * scale, oy + (b.y + b.inY) * scale,
                   ox + b.x * scale, oy + b.y * scale);
        qp.closeSubpath();
    }
    return qp;
}

// ── El degradado (core/graphics/shape.h ✓): el mismo tipo que viaja a QML y
// al .dcproj, con sus paradas (posición + color) y sus puntos. Solo se
// guarda si su tipo no es None (los archivos viejos, sin degradado, leen
// igual ✓).

inline QVariantMap gradientToVariant(const dcore::Gradient& g) {
    if (g.kind == dcore::Gradient::Kind::None) return {};
    QVariantMap m;
    m.insert("kind", g.kind == dcore::Gradient::Kind::Linear ? "linear" : "radial");
    m.insert("p0", QVariantList{double(g.x0), double(g.y0)});
    m.insert("p1", QVariantList{double(g.x1), double(g.y1)});
    QVariantList stops;
    stops.reserve(int(g.stops.size()));
    for (const dcore::GradientStop& st : g.stops) {
        const QColor c = QColor::fromRgbF(st.color[0], st.color[1], st.color[2], st.color[3]);
        stops << QVariantMap{{"pos", double(st.pos)}, {"color", c.name(QColor::HexArgb)}};
    }
    m.insert("stops", stops);
    return m;
}

inline dcore::Gradient gradientFromVariant(const QVariant& value) {
    dcore::Gradient g;
    const QVariantMap m = value.toMap();
    // Sin mapa, o con un tipo que no es lineal/radial: color plano (None ✓).
    const QString kind = m.value("kind").toString();
    if (kind == QLatin1String("linear")) g.kind = dcore::Gradient::Kind::Linear;
    else if (kind == QLatin1String("radial")) g.kind = dcore::Gradient::Kind::Radial;
    else return g;
    const QVariantList p0 = m.value("p0").toList();
    const QVariantList p1 = m.value("p1").toList();
    if (p0.size() == 2) { g.x0 = float(p0.at(0).toDouble()); g.y0 = float(p0.at(1).toDouble()); }
    if (p1.size() == 2) { g.x1 = float(p1.at(0).toDouble()); g.y1 = float(p1.at(1).toDouble()); }
    // Las paradas: al menos una; hasta las que la GPU dibuja (el tope del
    // push constant ✓; de más se pierden las que quedan fuera, avisado por
    // el modelo: el editor no deja más de este número ✓).
    for (const QVariant& v : m.value("stops").toList()) {
        if (g.stops.size() >= size_t(dcore::kMaxGradientStops)) break;
        const QVariantMap sm = v.toMap();
        dcore::GradientStop st;
        st.pos = float(std::clamp(sm.value("pos").toDouble(), 0.0, 1.0));
        const QColor c(sm.value("color").toString());
        if (c.isValid() && c.spec() != QColor::Invalid) {
            st.color[0] = float(c.redF());
            st.color[1] = float(c.greenF());
            st.color[2] = float(c.blueF());
            st.color[3] = float(c.alphaF());
        }
        g.stops.push_back(st);
    }
    if (g.stops.empty()) g.kind = dcore::Gradient::Kind::None;
    return g;
}

// El camino de QPainter, como el camino del núcleo (lo contrario de
// painterPath ✓): las curvas con sus tangentes RELATIVAS al punto ✓ y el
// cierre detectado ✓ (QPainterPath no lo marca como elemento aparte ✓).
//
// Con varios subtrazados, sale un camino POR CADA uno ✓ (el corte de un
// booleano puede dar varias piezas ✓).
inline std::vector<dcore::Path> pathsFromPainterPath(const QPainterPath& qp) {
    std::vector<dcore::Path> out;
    dcore::Path actual;
    const int n = qp.elementCount();
    for (int i = 0; i < n; ++i) {
        const QPainterPath::Element e = qp.elementAt(i);
        switch (e.type) {
            case QPainterPath::MoveToElement: {
                // Un MoveTo nuevo = un subtrazado nuevo ✓.
                if (!actual.vertices.empty()) out.push_back(actual);
                actual = dcore::Path();
                actual.vertices.push_back({float(e.x), float(e.y), 0, 0, 0, 0, false});
                break;
            }
            case QPainterPath::LineToElement:
                actual.vertices.push_back({float(e.x), float(e.y), 0, 0, 0, 0, false});
                break;
            case QPainterPath::CurveToElement: {
                if (i + 2 >= n || actual.vertices.empty()) break;
                const QPainterPath::Element c1 = qp.elementAt(i);
                const QPainterPath::Element c2 = qp.elementAt(i + 1);
                const QPainterPath::Element pt = qp.elementAt(i + 2);
                // La tangente de salida del vértice anterior y la de entrada
                // de este ✓ (relativas ✓).
                actual.vertices.back().outX = float(c1.x - actual.vertices.back().x);
                actual.vertices.back().outY = float(c1.y - actual.vertices.back().y);
                actual.vertices.push_back({float(pt.x), float(pt.y),
                                           float(c2.x - pt.x), float(c2.y - pt.y), 0, 0, false});
                i += 2;
                break;
            }
            default:
                break;
        }
    }
    if (!actual.vertices.empty()) out.push_back(actual);
    // El cierre: el último punto es el primero (QPainterPath no lo marca ✓) —
    // su tangente de ENTRADA es la del tramo de cierre ✓ (si no, la última
    // curva del trazado se straight-linea al dibujarlo ✗).
    for (dcore::Path& p : out) {
        if (p.vertices.size() <= 2) continue;
        const auto& a = p.vertices.front();
        const auto& b = p.vertices.back();
        if (std::abs(a.x - b.x) < 0.5f && std::abs(a.y - b.y) < 0.5f) {
            p.vertices[0].inX = b.inX;
            p.vertices[0].inY = b.inY;
            p.vertices.pop_back();
            p.vertices[0].closed = true;
        }
    }
    return out;
}

} // namespace dcore::studio
