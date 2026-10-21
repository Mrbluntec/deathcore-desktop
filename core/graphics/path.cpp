#include "path.h"
#include "../interchange/lottie_shapes.h"
#include "../interchange/path_trim.h"
#include <algorithm>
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
    // Con esquinas redondeadas: cada esquina se sustituye por dos puntos con
    // tangentes (un arco de Bézier ✓).
    const float k = r * 0.5523f;   // la constante del arco de circulo ✓
    struct Corner { float x, y, dx, dy; };
    const Corner corners[4] = {
        {x1 - r, y0 + r, -1, 0},   // arriba a la derecha
        {x1 - r, y1 - r, 0, -1},   // abajo a la derecha
        {x0 + r, y1 - r, 1, 0},    // abajo a la izquierda
        {x0 + r, y0 + r, 0, 1},    // arriba a la izquierda
    };
    for (const Corner& c : corners) {
        PathVertex v;
        v.x = c.x; v.y = c.y;
        v.inX = -c.dx * k; v.inY = -c.dy * k;
        v.outX = c.dx * k; v.outY = c.dy * k;
        p.vertices.push_back(v);
    }
    p.vertices[0].closed = true;
    return p;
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

std::vector<Path> trimPath(const Path& p, double startPct, double endPct, double offsetDeg) {
    std::vector<Path> out;
    for (const lottie::ShapePath& piece : lottie::trimPath(toLottie(p), startPct, endPct, offsetDeg))
        out.push_back(fromLottie(piece));
    return out;
}

} // namespace dcore
