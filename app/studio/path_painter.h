#pragma once
// ESCRITORIO · Estudio: el camino del núcleo (core/graphics/path.h) como lo
// entiende QPainter. Lo usan las máscaras y las formas de camino libre: una
// sola conversión, no dos verdades.
#include "../../core/graphics/path.h"
#include <QPainterPath>
#include <QVariantList>
#include <QVariantMap>
#include <cstddef>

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

} // namespace dcore::studio
