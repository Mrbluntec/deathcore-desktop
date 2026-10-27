// ESCRITORIO · transformación en el lienzo con «Seguir a» (emparentar).
//
//   mundo(capa, t) = mundo(padre, t) · parentInv · local(capa, t)
//
// parentInv es la inversa del mundo del padre en el instante del enlace (como
// la matriz "parent inverse" de Blender): al emparentar, la capa no salta.
// Sin padre, mundo = local (Clip::buildTransform), exactamente como antes.
#pragma once
#include "clip.h"
#include "timeline.h"
#include <cmath>

namespace dcore {

// mat3Mul y Mat3 viven en transform2d.h (el clip los necesita para componer
// con el transform de la pista ✓).

inline Mat3 mat3Inverse(const Mat3& x) {
    const float det = x.m[0] * x.m[4] - x.m[3] * x.m[1];
    if (std::fabs(det) < 1e-9f) return Mat3::identity();
    const float id = 1.f / det;
    Mat3 r = Mat3::identity();
    r.m[0] = x.m[4] * id;  r.m[1] = -x.m[1] * id;
    r.m[3] = -x.m[3] * id; r.m[4] = x.m[0] * id;
    r.m[6] = -(r.m[0] * x.m[6] + r.m[3] * x.m[7]);
    r.m[7] = -(r.m[1] * x.m[6] + r.m[4] * x.m[7]);
    return r;
}

inline Mat3 mat3FromParentInv(const float p[6]) {
    Mat3 r = Mat3::identity();
    r.m[0] = p[0]; r.m[1] = p[1]; r.m[3] = p[2]; r.m[4] = p[3]; r.m[6] = p[4]; r.m[7] = p[5];
    return r;
}

inline const Clip* findClipIn(const Timeline& tl, ClipId id) {
    if (!id) return nullptr;
    for (auto* tracks : {&tl.videoTracks(), &tl.audioTracks()})
        for (auto& t : *tracks) if (Clip* c = t->find(id)) return c;
    return nullptr;
}

// Cadena de padres con tope (8) contra ciclos.
inline Mat3 worldTransform(const Timeline& tl, const Clip& c, TimeUs t, float aspect = 1.f, int depth = 0) {
    const Mat3 local = c.buildTransform(t, aspect);
    if (!c.parentId || depth >= 8 || c.parentId == c.id) return local;
    const Clip* p = findClipIn(tl, c.parentId);
    if (!p) return local;
    return mat3Mul(worldTransform(tl, *p, t, aspect, depth + 1), mat3Mul(mat3FromParentInv(c.parentInv), local));
}

// La MISMA cadena de padres pero SIN el transform local del clip: la parte
// que hereda el clip de sus ancestros («Seguir a») ✓.
//
// La ruta 3D la necesita aparte: su transform local no es un afín de NDC sino
// la proyección de la capa, y la cadena se le compone ENCIMA (en NDC, igual
// que en el 2D ✓ — así el 3D sigue siendo una extensión del 2D).
inline Mat3 ancestorTransform(const Timeline& tl, const Clip& c, TimeUs t, float aspect = 1.f, int depth = 0) {
    if (!c.parentId || depth >= 8 || c.parentId == c.id) return Mat3::identity();
    const Clip* p = findClipIn(tl, c.parentId);
    if (!p) return Mat3::identity();
    return mat3Mul(worldTransform(tl, *p, t, aspect, depth + 1), mat3FromParentInv(c.parentInv));
}

} // namespace dcore
