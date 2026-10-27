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

// mat3Mul vive en clip.h (junto a Mat3): el clip lo necesita para componer
// con el transform de la pista.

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

inline const Track* findTrackOf(const Timeline& tl, ClipId id) {
    if (!id) return nullptr;
    for (auto* tracks : {&tl.videoTracks(), &tl.audioTracks()})
        for (auto& t : *tracks) if (t->find(id)) return t.get();
    return nullptr;
}

// Matriz 4×4 local de un clip en píxeles de la composición (incluye sus
// comportamientos, pivote 2D/3D y orientación 3D).
inline Mat4 clipModelMatrix3D(const Clip& c, TimeUs t, float halfW, float halfH) {
    float scx = c.sx.evaluate(t), scy = c.sy.evaluate(t);
    float r = c.rot.evaluate(t);
    float tx = c.px.evaluate(t), ty = c.py.evaluate(t);
    if (!c.behaviors.empty()) {
        const TimeUs l = t - c.start;
        const float k = applyBehaviors(c.behaviors, "scale", 1.f, l, c.duration);
        scx *= k; scy *= k;
        r = applyBehaviors(c.behaviors, "rotation", r, l, c.duration);
        tx = applyBehaviors(c.behaviors, "pos_x", tx, l, c.duration);
        ty = applyBehaviors(c.behaviors, "pos_y", ty, l, c.duration);
    }
    const float ancX = c.ax.evaluate(t), ancY = c.ay.evaluate(t);
    // En 2D un giro positivo `r` va en sentido horario en pantalla (Y hacia
    // abajo); en el mundo 3D (Y hacia arriba) equivale a −r sobre +Z.
    return layerModelMatrix(c.layer3d, t, tx, ty, scx, scy, -r, ancX, ancY, halfW, halfH);
}

// Cadena de emparentado 3D (tope 8 contra ciclos): multiplica las matrices 4×4
// de modelo del padre y de la hija en el espacio 3D antes de proyectar.
inline Mat4 worldModelMatrix3D(const Timeline& tl, const Clip& c, TimeUs t,
                               float halfW, float halfH, int depth = 0) {
    const Mat4 local = clipModelMatrix3D(c, t, halfW, halfH);
    if (!c.parentId || depth >= 8 || c.parentId == c.id) return local;
    const Clip* p = findClipIn(tl, c.parentId);
    if (!p) return local;
    return mat4Mul(worldModelMatrix3D(tl, *p, t, halfW, halfH, depth + 1), local);
}

// ¿La capa (o alguno de sus padres) está en 3D?
inline bool isChain3D(const Timeline& tl, const Clip& c, int depth = 0) {
    if (c.layer3d.is3D) return true;
    if (!c.parentId || depth >= 8 || c.parentId == c.id) return false;
    const Clip* p = findClipIn(tl, c.parentId);
    return p ? isChain3D(tl, *p, depth + 1) : false;
}

// Profundidad de una capa 3D (o hija de una capa 3D) en el espacio de la
// cámara, incluyendo toda la cadena de padres (`worldModelMatrix3D`).
inline float worldLayerDepth(const Timeline& tl, const Clip& c, TimeUs t,
                             float halfW, float halfH) {
    if (!isChain3D(tl, c)) return 0.f;
    const Mat4 model = worldModelMatrix3D(tl, c, t, halfW, halfH);
    const Camera3D cam = tl.camera.camera(t);
    const float dx = model.at(3, 0) - cam.x;
    const float dy = model.at(3, 1) - cam.y;
    const float dz = model.at(3, 2) - cam.z;
    const Mat4 rot = mat4FromQuat(cam.rot);
    float vx, vy, vz;
    mat4MulPoint(rot, dx, dy, dz, vx, vy, vz);
    return -vz;
}

// Cadena de padres con tope (8) contra ciclos. Si la capa es 3D, proyecta su
// modelo 3D con la cámara de la composición en una homografía 3×3 (`Mat3`).
inline Mat3 worldTransform(const Timeline& tl, const Clip& c, TimeUs t, float aspect = 1.f, int depth = 0) {
    if (depth == 0 && isChain3D(tl, c)) {
        const float k = aspect > 0.f ? aspect : 1.f;
        const float halfH = 540.f;
        const float halfW = halfH / k;
        const Mat4 model = worldModelMatrix3D(tl, c, t, halfW, halfH);
        Mat3 proj = Mat3::identity();
        projectModelMatrix3D(model, halfW, halfH, tl.camera, t, proj.m);
        if (const Track* tr = findTrackOf(tl, c.id); tr && tr->hasLayerTransform())
            proj = mat3Mul(tr->buildTransform(t, aspect), proj);
        return proj;
    }
    Mat3 local = c.buildTransform(t, aspect);
    if (const Track* tr = findTrackOf(tl, c.id); tr && tr->hasLayerTransform())
        local = mat3Mul(tr->buildTransform(t, aspect), local);
    if (!c.parentId || depth >= 8 || c.parentId == c.id) return local;
    const Clip* p = findClipIn(tl, c.parentId);
    if (!p) return local;
    return mat3Mul(worldTransform(tl, *p, t, aspect, depth + 1), mat3Mul(mat3FromParentInv(c.parentInv), local));
}

} // namespace dcore
