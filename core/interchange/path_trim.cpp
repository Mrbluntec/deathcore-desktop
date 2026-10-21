#include "path_trim.h"
#include <algorithm>
#include <cmath>

namespace dcore::lottie {

namespace {

// Un tramo de Bézier cúbica, del punto i al i+1: P0 es el punto, P1 el punto
// más su tangente de salida, P2 el siguiente más su tangente de entrada y P3
// el siguiente punto.
struct Cubic {
    double x[4], y[4];
};

Cubic cubicBetween(const ShapeVertex& a, const ShapeVertex& b) {
    return Cubic{{a.x, a.x + a.outX, b.x + b.inX, b.x},
                 {a.y, a.y + a.outY, b.y + b.inY, b.y}};
}

double cubicAt(const Cubic& c, double t) {
    const double u = 1.0 - t;
    return u * u * u * c.x[0] + 3 * u * u * t * c.x[1] + 3 * u * t * t * c.x[2] + t * t * t * c.x[3];
}
double cubicAtY(const Cubic& c, double t) {
    const double u = 1.0 - t;
    return u * u * u * c.y[0] + 3 * u * u * t * c.y[1] + 3 * u * t * t * c.y[2] + t * t * t * c.y[3];
}

// La longitud de la curva, medida con muestras (suficiente: el error es
// menor que una centésima del píxel con 16 muestras).
double cubicLength(const Cubic& c, int samples = 16) {
    double len = 0, px = c.x[0], py = c.y[0];
    for (int i = 1; i <= samples; ++i) {
        const double t = double(i) / samples;
        const double x = cubicAt(c, t), y = cubicAtY(c, t);
        len += std::hypot(x - px, y - py);
        px = x; py = y;
    }
    return len;
}

// Corta la curva en t (De Casteljau) y devuelve el punto de corte con sus
// tangentes: la parte izquierda y la derecha.
void splitCubic(const Cubic& c, double t, double& cx, double& cy,
                double& leftInX, double& leftInY, double& leftOutX, double& leftOutY,
                double& rightInX, double& rightInY, double& rightOutX, double& rightOutY) {
    const double q0x = c.x[0] + (c.x[1] - c.x[0]) * t, q0y = c.y[0] + (c.y[1] - c.y[0]) * t;
    const double q1x = c.x[1] + (c.x[2] - c.x[1]) * t, q1y = c.y[1] + (c.y[2] - c.y[1]) * t;
    const double q2x = c.x[2] + (c.x[3] - c.x[2]) * t, q2y = c.y[2] + (c.y[3] - c.y[2]) * t;
    const double r0x = q0x + (q1x - q0x) * t, r0y = q0y + (q1y - q0y) * t;
    const double r1x = q1x + (q2x - q1x) * t, r1y = q1y + (q2y - q1y) * t;
    const double sx = r0x + (r1x - r0x) * t, sy = r0y + (r1y - r0y) * t;
    cx = sx; cy = sy;
    // La parte izquierda es P0,Q0,R0,S: su tangente de salida en P0 va hacia
    // Q0 y la de entrada en S viene de R0.
    leftOutX = q0x - c.x[0]; leftOutY = q0y - c.y[0];
    leftInX = sx - r0x;  leftInY = sy - r0y;
    // La parte derecha es S,R1,Q2,P3: su tangente de salida en S va hacia R1
    // y la de entrada en P3 viene de Q2.
    rightOutX = r1x - sx;  rightOutY = r1y - sy;
    rightInX = q2x - c.x[3]; rightInY = q2y - c.y[3];
}

// El estado del recorrido: los segmentos del trazado con su longitud y la
// longitud acumulada hasta el comienzo de cada uno.
struct Segments {
    std::vector<double> len;      // longitud de cada segmento
    std::vector<double> start;    // longitud acumulada al começo de cada uno
    double total = 0;
};

Segments segmentsOf(const ShapePath& path) {
    Segments s;
    const size_t n = path.vertices.size();
    if (n < 2) return s;
    const bool closed = path.vertices[0].closed;
    const size_t count = closed ? n : n - 1;
    s.len.reserve(count);
    s.start.reserve(count);
    for (size_t i = 0; i < count; ++i) {
        s.start.push_back(s.total);
        s.len.push_back(cubicLength(cubicBetween(path.vertices[i], path.vertices[(i + 1) % n])));
        s.total += s.len.back();
    }
    return s;
}

// Recorta el trazado entre dos longitudes absolutas (a <= b). Devuelve el
// trozo (como un trazado nuevo) o vacío si el tramo no cae en este trazado.
ShapePath slicePath(const ShapePath& path, const Segments& segs, double a, double b) {
    ShapePath out;
    const size_t n = path.vertices.size();
    if (n < 2 || b <= a) return out;
    const bool closed = path.vertices[0].closed;
    const size_t count = closed ? n : n - 1;
    const double eps = 1e-6;

    // El segmento donde cae el principio y el donde cae el final.
    auto locate = [&](double dist, size_t& seg, double& t) {
        seg = count - 1;
        for (size_t i = 0; i < count; ++i) {
            if (dist <= segs.start[i] + segs.len[i] || i == count - 1) { seg = i; break; }
        }
        const double local = segs.len[seg] > 1e-9 ? (dist - segs.start[seg]) / segs.len[seg] : 0.0;
        t = std::clamp(local, 0.0, 1.0);
    };
    size_t s0 = 0, s1 = 0;
    double t0 = 0, t1 = 0;
    locate(a, s0, t0);
    locate(b, s1, t1);

    // Un vértice del trazado, ya sin la marca de cerrado.
    auto vtx = [&](size_t i) {
        ShapeVertex v = path.vertices[i % n];
        v.closed = false;
        return v;
    };
    // El corte dentro de un segmento: el punto y sus tangentes.
    struct Cut { double x = 0, y = 0, inX = 0, inY = 0, outX = 0, outY = 0; };
    auto cutAt = [&](size_t seg, double t) {
        Cut c;
        const Cubic cub = cubicBetween(path.vertices[seg], path.vertices[(seg + 1) % n]);
        double cx, cy, lInX, lInY, lOutX, lOutY, rInX, rInY, rOutX, rOutY;
        splitCubic(cub, t, cx, cy, lInX, lInY, lOutX, lOutY, rInX, rInY, rOutX, rOutY);
        c.x = cx; c.y = cy;
        c.inX = lInX; c.inY = lInY;
        c.outX = rOutX; c.outY = rOutY;
        return c;
    };

    // ── El principio del trozo ──
    size_t firstWhole = 0;     // el primer vértice entero que va después
    if (t0 <= eps) {
        out.vertices.push_back(vtx(s0));
        firstWhole = s0 + 1;
    } else if (t0 >= 1.0 - eps) {
        // El corte cae justo en el siguiente vértice: ese vértice es el
        // principio del trozo (con su tangente de entrada corregida).
        ShapeVertex v = vtx(s0 + 1);
        const Cut c = cutAt(s0, t0);
        v.inX = float(c.inX); v.inY = float(c.inY);
        out.vertices.push_back(v);
        firstWhole = s0 + 2;
    } else {
        const Cut c = cutAt(s0, t0);
        ShapeVertex v;
        v.x = float(c.x); v.y = float(c.y);
        v.inX = float(c.inX); v.inY = float(c.inY);
        v.outX = float(c.outX); v.outY = float(c.outY);
        out.vertices.push_back(v);
        firstWhole = s0 + 1;
    }

    // ── El final del trozo ──
    size_t midLast = 0;        // el último vértice entero del medio
    bool endIsCut = false;
    Cut endCut;
    size_t endIndex = 0;
    if (t1 <= eps) {
        midLast = s1 > 0 ? s1 - 1 : 0;
        endIndex = s1;
    } else if (t1 >= 1.0 - eps) {
        midLast = s1;
        endIndex = s1 + 1;
    } else {
        midLast = s1;
        endIsCut = true;
        endCut = cutAt(s1, t1);
    }

    // Los vértices enteros del medio (sin repetir los extremos).
    for (size_t i = firstWhole; i <= midLast && out.vertices.size() < n + 2; ++i)
        out.vertices.push_back(vtx(i));

    // Y el final.
    if (endIsCut) {
        ShapeVertex v;
        v.x = float(endCut.x); v.y = float(endCut.y);
        v.inX = float(endCut.inX); v.inY = float(endCut.inY);
        v.outX = float(endCut.outX); v.outY = float(endCut.outY);
        out.vertices.push_back(v);
    } else {
        out.vertices.push_back(vtx(endIndex));
    }
    return out;
}

} // namespace

double pathLength(const ShapePath& path) {
    return segmentsOf(path).total;
}

std::vector<ShapePath> trimPath(const ShapePath& path, double startPct, double endPct, double offsetDeg) {
    std::vector<ShapePath> out;
    const Segments segs = segmentsOf(path);
    const double total = segs.total;
    if (total <= 1e-6) return out;

    // El rango, en porcentajes y con el desplazamiento en grados.
    double s = std::clamp(startPct, 0.0, 100.0) / 100.0;
    double e = std::clamp(endPct, 0.0, 100.0) / 100.0;
    // Un rango que da la vuelta (inicio > fin) NO se reordena: son dos
    // trozos (el stroked pasa por el final del trazado y vuelve al
    // principio), que es lo que hace un "escribir en" que da la vuelta.
    if (e - s >= 0.9999) {
        out.push_back(path);       // el rango es todo el trazado
        return out;
    }
    // El desplazamiento gira el rango alrededor del trazado.
    const double shift = std::fmod(offsetDeg, 360.0) / 360.0;
    s = s + shift;
    e = e + shift;
    s -= std::floor(s);
    e -= std::floor(e);

    const double a = s * total, b = e * total;
    if (e > s) {
        ShapePath piece = slicePath(path, segs, a, b);
        if (!piece.vertices.empty()) out.push_back(std::move(piece));
    } else {
        // El rango da la vuelta: son dos trozos.
        ShapePath p1 = slicePath(path, segs, a, total);
        ShapePath p2 = slicePath(path, segs, 0, b);
        if (!p1.vertices.empty()) out.push_back(std::move(p1));
        if (!p2.vertices.empty()) out.push_back(std::move(p2));
    }
    return out;
}

} // namespace dcore::lottie
