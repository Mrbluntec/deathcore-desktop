#include "path.h"
#include "../util/pi.h"
#include "../interchange/lottie_shapes.h"
#include "../interchange/path_trim.h"
#include <algorithm>
#include <array>
#include <cmath>

namespace dcore {

void Path::bounds(float& x0, float& y0, float& x1, float& y1) const {
    if (vertices.empty()) { x0 = y0 = x1 = y1 = 0; return; }
    x0 = y0 = 1e30f; x1 = y1 = -1e30f;
    for (const PathVertex& v : vertices) {
        x0 = std::min(x0, v.x); y0 = std::min(y0, v.y);
        x1 = std::max(x1, v.x); y1 = std::max(y1, v.y);
    }
}

Path rectanglePath(float cx, float cy, float w, float h, float radius) {
    Path p;
    const float x0 = cx - w / 2, y0 = cy - h / 2;
    const float x1 = cx + w / 2, y1 = cy + h / 2;
    const float r = std::clamp(radius, 0.f, std::min(w, h) / 2);
    if (r <= 0.5f) {
        p.vertices.push_back({x0, y0, 0, 0, 0, 0, true});
        p.vertices.push_back({x1, y0, 0, 0, 0, 0, true});
        p.vertices.push_back({x1, y1, 0, 0, 0, 0, true});
        p.vertices.push_back({x0, y1, 0, 0, 0, 0, true});
        return p;
    }
    // Con esquinas redondeadas: el camino va por los PUNTOS DE TANGENCIA de
    // los arcos (ocho vértices ✓): los lados rectos unen dos de ellos con
    // las tangentes a CERO ✓ (para que el tramo sea recto ✓) y cada arco
    // lleva sus dos tangentes ✓ (la constante del arco de círculo ✓).
    const float k = r * 0.5523f;
    struct V { float x, y, inX, inY, outX, outY; };
    // La "entrada" mira HACIA ATRÁS (el punto de control va antes del
    // vértice ✓) y la "salida" hacia delante ✓.
    const V vs[8] = {
        {x0 + r, y0,      -k,    0.f,   0.f,   0.f},   // el lado de arriba
        {x1 - r, y0,       0.f,   0.f,   k,     0.f},   // el arco de arriba a la derecha
        {x1,     y0 + r,   0.f,  -k,     0.f,   0.f},   // el lado de la derecha
        {x1,     y1 - r,   0.f,   0.f,   0.f,   k},     // el arco de abajo a la derecha
        {x1 - r, y1,       k,     0.f,   0.f,   0.f},   // el lado de abajo
        {x0 + r, y1,       0.f,   0.f,  -k,     0.f},   // el arco de abajo a la izquierda
        {x0,     y1 - r,   0.f,   k,     0.f,   0.f},   // el lado de la izquierda
        {x0,     y0 + r,   0.f,   0.f,   0.f,  -k},     // el arco de arriba a la izquierda
    };
    for (const V& v : vs) {
        PathVertex w;
        w.x = v.x; w.y = v.y;
        w.inX = v.inX; w.inY = v.inY;
        w.outX = v.outX; w.outY = v.outY;
        p.vertices.push_back(w);
    }
    p.vertices[0].closed = true;
    return p;
}

Path ellipsePath(float cx, float cy, float w, float h) {
    Path p;
    const float rx = w * 0.5f, ry = h * 0.5f;
    // La constante del arco de círculo (el cuadrado de 2/3 de la altura del
    // cubo ✓), la misma que usa Qt para su elipse ✓.
    const float kx = rx * 0.5522847498f, ky = ry * 0.5522847498f;
    // Los cuatro puntos cardinales, con sus tangentes (relativas al punto ✓).
    PathVertex top;    top.x = cx;        top.y = cy - ry;    top.inX = -kx; top.inY = 0.f; top.outX = kx; top.outY = 0.f;
    PathVertex right;  right.x = cx + rx;  right.y = cy;        right.inX = 0.f; right.inY = -ky; right.outX = 0.f; right.outY = ky;
    PathVertex bottom; bottom.x = cx;     bottom.y = cy + ry;  bottom.inX = kx; bottom.inY = 0.f; bottom.outX = -kx; bottom.outY = 0.f;
    PathVertex left;   left.x = cx - rx;  left.y = cy;        left.inX = 0.f; left.inY = ky; left.outX = 0.f; left.outY = -ky;
    top.closed = true;
    p.vertices = {top, right, bottom, left};
    return p;
}

Path starPath(float cx, float cy, float w, float h, int points, float inner) {
    Path p;
    const int n = std::max(3, points);
    // Con el radio interior a 1 (o más) es un POLÍGONO: todos los vértices
    // al mismo radio. Con menos, es una ESTRELLA: los vértices alternan entre
    // el radio exterior y el interior ✓.
    const bool star = inner < 0.999f;
    const int total = star ? n * 2 : n;
    const float rx = w * 0.5f, ry = h * 0.5f;
    for (int i = 0; i < total; ++i) {
        const double a = -M_PI / 2.0 + 2.0 * M_PI * double(i) / double(total);
        const float r = (star && (i % 2)) ? float(inner) : 1.f;
        PathVertex v;
        v.x = float(cx + std::cos(a) * rx * r);
        v.y = float(cy + std::sin(a) * ry * r);
        p.vertices.push_back(v);
    }
    p.vertices.front().closed = true;   // el camino se cierra ✓
    return p;
}

Path linePath(float cx, float cy, float w) {
    Path p;
    PathVertex a; a.x = cx - w * 0.5f; a.y = cy;
    PathVertex b; b.x = cx + w * 0.5f; b.y = cy;
    p.vertices = {a, b};   // abierta: una línea no se cierra ✓
    return p;
}

void arrowPaths(float cx, float cy, float w, float h, Path* body, Path* head) {
    if (!body || !head) return;
    const float headLen = std::min(h, w * 0.35f);
    const float headHalf = headLen * 0.6f;
    *body = linePath(cx, cy, w);
    Path p;
    PathVertex a; a.x = cx + w * 0.5f - headLen; a.y = cy - headHalf;
    PathVertex b; b.x = cx + w * 0.5f;           b.y = cy;
    PathVertex c; c.x = cx + w * 0.5f - headLen; c.y = cy + headHalf;
    p.vertices = {a, b, c};   // abierta ✓
    *head = p;
}

namespace {
// El camino del Lottie, que es el mismo modelo ✓: se traduce una vez ✓.
lottie::ShapePath toLottie(const Path& p) {
    lottie::ShapePath out;
    out.vertices.reserve(p.vertices.size());
    for (const PathVertex& v : p.vertices)
        out.vertices.push_back({v.x, v.y, v.inX, v.inY, v.outX, v.outY, v.closed});
    return out;
}
Path fromLottie(const lottie::ShapePath& p) {
    Path out;
    out.vertices.reserve(p.vertices.size());
    for (const lottie::ShapeVertex& v : p.vertices)
        out.vertices.push_back({v.x, v.y, v.inX, v.inY, v.outX, v.outY, v.closed});
    return out;
}
} // namespace

float pathLength(const Path& p) { return lottie::pathLength(toLottie(p)); }

std::vector<PathPoint> tessellate(const Path& p, float tolerance) {
    std::vector<PathPoint> out;
    const size_t n = p.vertices.size();
    if (n < 2) return out;
    const float tol = std::max(0.01f, tolerance);

    // Un tramo de Bézier (cúbica) entre dos vértices ✓.
    auto cubic = [&](size_t i) {
        const PathVertex& a = p.vertices[i];
        const PathVertex& b = p.vertices[(i + 1) % n];
        return std::array<double, 8>{
            double(a.x), double(a.y), double(a.x + a.outX), double(a.y + a.outY),
            double(b.x + b.inX), double(b.y + b.inY), double(b.x), double(b.y)};
    };
    // El punto de la curva en t ✓.
    auto at = [&](const std::array<double, 8>& c, double t) {
        const double u = 1 - t;
        return std::pair<double, double>{
            u * u * u * c[0] + 3 * u * u * t * c[2] + 3 * u * t * t * c[4] + t * t * t * c[6],
            u * u * u * c[1] + 3 * u * u * t * c[3] + 3 * u * t * t * c[5] + t * t * t * c[7]};
    };

    out.push_back({p.vertices[0].x, p.vertices[0].y});
    const size_t segments = p.vertices[0].closed ? n : n - 1;
    for (size_t i = 0; i < segments; ++i) {
        const auto c = cubic(i);
        // Cuántos tramos hacen falta: se prueban y se mide el error ✓ (la
        // distancia del punto medio de la curva a la recta ✓).
        // Cuantos trozos hacen falta: el error de una polilinea que sigue la
        // curva es, aproximadamente, la desviacion del tramo (cuanto se separa
        // de la recta entre sus extremos ✓) entre el numero de trozos al
        // cuadrado ✓.
        const auto m = at(c, 0.5);
        const double dx = c[6] - c[0], dy = c[7] - c[1];
        const double len = std::hypot(dx, dy);
        const double flat = len > 1e-9 ? std::fabs((m.first - c[0]) * dy - (m.second - c[1]) * dx) / len
                                       : std::hypot(m.first - c[0], m.second - c[1]);
        int steps = 1;
        while (steps < 64 && flat / double(steps * steps) > tol) ++steps;
        for (int k = 1; k <= steps; ++k) {
            const auto q = at(c, double(k) / steps);
            out.push_back({float(q.first), float(q.second)});
        }
    }
    return out;
}

namespace {
double signedArea(const std::vector<PathPoint>& pts) {
    double a = 0;
    for (size_t i = 0; i < pts.size(); ++i) {
        const PathPoint& p = pts[i];
        const PathPoint& q = pts[(i + 1) % pts.size()];
        a += double(p.x) * q.y - double(q.x) * p.y;
    }
    return a * 0.5;
}

double cross(const PathPoint& a, const PathPoint& b, const PathPoint& c) {
    return double(b.x - a.x) * double(c.y - a.y) - double(b.y - a.y) * double(c.x - a.x);
}

bool pointInTriangle(const PathPoint& p, const PathPoint& a, const PathPoint& b, const PathPoint& c) {
    const double d1 = cross(a, b, p), d2 = cross(b, c, p), d3 = cross(c, a, p);
    const bool neg = d1 < -1e-6 || d2 < -1e-6 || d3 < -1e-6;
    const bool pos = d1 > 1e-6 || d2 > 1e-6 || d3 > 1e-6;
    return !(neg && pos);
}
} // namespace

std::vector<PathTriangle> fillTriangles(const Path& p, float tolerance) {
    std::vector<PathTriangle> out;
    std::vector<PathPoint> pts = tessellate(p, tolerance);
    if (pts.size() < 3) return out;

    // Sin puntos repetidos (el último de un camino cerrado es el primero).
    std::vector<PathPoint> q;
    q.reserve(pts.size());
    for (const PathPoint& pt : pts)
        if (q.empty() || std::hypot(q.back().x - pt.x, q.back().y - pt.y) > 1e-5f) q.push_back(pt);
    if (q.size() > 1 && std::hypot(q.front().x - q.back().x, q.front().y - q.back().y) <= 1e-5f) q.pop_back();
    if (q.size() < 3) return out;
    // Sentido antihorario: las pruebas de oído lo suponen.
    if (signedArea(q) < 0) std::reverse(q.begin(), q.end());

    std::vector<int> idx(q.size());
    for (size_t i = 0; i < q.size(); ++i) idx[i] = int(i);
    size_t guard = q.size() * q.size() + 1;
    while (idx.size() > 3 && guard--) {
        bool found = false;
        for (size_t i = 0; i < idx.size(); ++i) {
            const int ia = idx[(i + idx.size() - 1) % idx.size()];
            const int ib = idx[i];
            const int ic = idx[(i + 1) % idx.size()];
            const PathPoint& a = q[size_t(ia)];
            const PathPoint& b = q[size_t(ib)];
            const PathPoint& c = q[size_t(ic)];
            if (cross(a, b, c) <= 1e-6) continue;   // reflejo (o degenerado)
            bool ear = true;
            for (int j : idx) {
                if (j == ia || j == ib || j == ic) continue;
                if (pointInTriangle(q[size_t(j)], a, b, c)) { ear = false; break; }
            }
            if (!ear) continue;
            out.push_back({a, b, c});
            idx.erase(idx.begin() + ptrdiff_t(i));
            found = true;
            break;
        }
        if (!found) break;   // camino que se cruza: no hay oído limpio
    }
    if (idx.size() == 3) {
        const PathPoint& a = q[size_t(idx[0])];
        const PathPoint& b = q[size_t(idx[1])];
        const PathPoint& c = q[size_t(idx[2])];
        if (std::abs(cross(a, b, c)) > 1e-6) out.push_back({a, b, c});
    }
    return out;
}

std::vector<PathTriangle> strokeTriangles(const Path& p, float width, float tolerance) {
    std::vector<PathTriangle> out;
    std::vector<PathPoint> pts = tessellate(p, tolerance);
    if (pts.size() < 2 || width <= 0) return out;
    if (std::hypot(pts.front().x - pts.back().x, pts.front().y - pts.back().y) <= 1e-5f) pts.pop_back();
    if (pts.size() < 2) return out;
    const bool closed = p.vertices.front().closed;
    const float h = width * 0.5f;
    auto add = [&](const PathPoint& a, const PathPoint& b, const PathPoint& c) {
        if (std::abs(cross(a, b, c)) > 1e-7) out.push_back({a, b, c});
    };
    auto quad = [&](const PathPoint& a, const PathPoint& b, const PathPoint& c, const PathPoint& d) {
        add(a, b, c); add(a, c, d);
    };
    auto fan = [&](const PathPoint& c, double a0, double a1) {
        constexpr int kSteps = 8;
        PathPoint prev{c.x + float(std::cos(a0)) * h, c.y + float(std::sin(a0)) * h};
        for (int i = 1; i <= kSteps; ++i) {
            const double a = a0 + (a1 - a0) * double(i) / kSteps;
            PathPoint cur{c.x + float(std::cos(a)) * h, c.y + float(std::sin(a)) * h};
            add(c, prev, cur);
            prev = cur;
        }
    };

    const size_t n = pts.size();
    const size_t segs = closed ? n : n - 1;
    for (size_t i = 0; i < segs; ++i) {
        const PathPoint& a = pts[i];
        const PathPoint& b = pts[(i + 1) % n];
        const double dx = double(b.x) - a.x, dy = double(b.y) - a.y;
        const double len = std::hypot(dx, dy);
        if (len < 1e-6) continue;
        const double nx = -dy / len * h, ny = dx / len * h;
        const PathPoint a0{a.x + float(nx), a.y + float(ny)};
        const PathPoint a1{a.x - float(nx), a.y - float(ny)};
        const PathPoint b0{b.x + float(nx), b.y + float(ny)};
        const PathPoint b1{b.x - float(nx), b.y - float(ny)};
        quad(a0, b0, b1, a1);
    }
    // Uniones: un disco pequeño en cada vértice (solape permitido con stencil).
    for (size_t i = 0; i < n; ++i) {
        if (!closed && (i == 0 || i + 1 == n)) continue;
        fan(pts[i], 0, 2 * 3.14159265358979323846);
    }
    if (!closed) {   // tapas redondas
        const PathPoint& a = pts.front();
        const PathPoint& b = pts.back();
        const double aAng = std::atan2(double(pts[1].y) - a.y, double(pts[1].x) - a.x);
        const double bAng = std::atan2(double(b.y) - pts[n - 2].y, double(b.x) - pts[n - 2].x);
        fan(a, aAng + 1.5707963267948966, aAng + 4.71238898038468985769);
        fan(b, bAng - 1.5707963267948966, bAng + 1.5707963267948966);
    }
    return out;
}

namespace {
void appendTriangles(std::vector<PathMeshVertex>& out, const std::vector<PathTriangle>& tris) {
    out.reserve(out.size() + tris.size() * 3);
    for (const PathTriangle& t : tris) {
        out.push_back({t.a.x, t.a.y});
        out.push_back({t.b.x, t.b.y});
        out.push_back({t.c.x, t.c.y});
    }
}
} // namespace

PathMesh buildPathMesh(const Path& p, float strokeWidth, float tolerance) {
    return buildShapeMesh(&p, {p}, strokeWidth, tolerance);
}

PathMesh buildShapeMesh(const Path* fill, const std::vector<Path>& strokes,
                         float strokeWidth, float tolerance) {
    PathMesh m;
    if (fill && fill->vertices.size() >= 3)
        appendTriangles(m.fill, fillTriangles(*fill, tolerance));
    if (strokeWidth > 0)
        for (const Path& p : strokes)
            appendTriangles(m.stroke, strokeTriangles(p, strokeWidth, tolerance));
    return m;
}

std::vector<Path> trimPath(const Path& p, double startPct, double endPct, double offsetDeg) {
    std::vector<Path> out;
    for (const lottie::ShapePath& piece : lottie::trimPath(toLottie(p), startPct, endPct, offsetDeg))
        out.push_back(fromLottie(piece));
    return out;
}

} // namespace dcore
