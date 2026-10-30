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

// La profundidad de campo de una capa 3D, como la necesita el shader de
// bokeh (render/effects/dof_bokeh.*). La capa es un plano, así que su
// profundidad de cámara es LINEAL en sus coordenadas de textura (u, v ∈ 0..1):
// la tercera fila de la homografía que dibuja la capa es z/D. De ahí, el radio
// del desenfoque por texel sale exacto en cada punto, también con la capa
// inclinada (el desenfoque progresivo de EffectCraft):
//   z(u, v)  = a·u + b·v + c                        (px del mundo)
//   radio_u  = kU · |z − foco|   ·   radio_v = kV · |z − foco|   (en u, v)
// con kU = apertura·nivel / (4·|U|·D). El CoC de EffectCraft es un diámetro
// en píxeles de pantalla; u ∈ 0..1 ocupa 2·|U|·D/z píxeles en pantalla, así
// que radio_u = (CoC/2) / (2·|U|·D/z) y la z se cancela. Es exacto mirando de
// frente; con la capa muy inclinada ignora el escorzo dentro del plano.
struct LayerDofPass {
    float a = 0, b = 0, c = 0;     // z(u, v)
    float kU = 0, kV = 0;          // radio en u y en v por px de desenfoque
    float focus = 0;
    int irisSides = 0;
    float irisRotationRad = 0;
};
inline bool layerDofPass(const Timeline& tl, const Clip& c, TimeUs t, float aspect, LayerDofPass* out) {
    const Camera3DData& cam = tl.camera;
    if (!cam.enabled || !cam.dofEnabled || !isChain3D(tl, c)) return false;
    const float k = aspect > 0.f ? aspect : 1.f;
    const float halfH = 540.f, halfW = halfH / k;            // como worldTransform
    const Mat4 model = worldModelMatrix3D(tl, c, t, halfW, halfH);
    float h[9];
    projectModelMatrix3D(model, halfW, halfH, cam, t, h);
    const float fovY = std::clamp(cam.fov.evaluate(t), 5.f, 160.f);
    const float D = halfH / std::tan(fovY * 0.5f * 3.14159265358979f / 180.f);
    // z(fit) = D·(h2·fx + h5·fy + h8), con fx = 2u − 1 y fy = 2v − 1.
    out->a = 2.f * D * h[2];
    out->b = 2.f * D * h[5];
    out->c = D * (h[8] - h[2] - h[5]);
    const float lenU = std::hypot(model.at(0, 0), model.at(0, 1), model.at(0, 2)) * halfW;
    const float lenV = std::hypot(model.at(1, 0), model.at(1, 1), model.at(1, 2)) * halfH;
    const float strength = std::max(0.f, cam.dofAperture.evaluate(t)) * std::max(0.f, cam.dofBlur.evaluate(t)) / 100.f;
    if (strength <= 0.f || lenU < 1e-6f || lenV < 1e-6f) return false;
    out->kU = strength / (4.f * lenU * D);
    out->kV = strength / (4.f * lenV * D);
    out->focus = cam.dofFocus.evaluate(t);
    out->irisSides = cam.irisSides >= 3 ? std::min(cam.irisSides, 10) : 0;
    out->irisRotationRad = cam.irisRotation.evaluate(t) * 3.14159265358979f / 180.f;
    return true;
}

// ── El Z-BUFFER del 3D: la profundidad de una capa, píxel a píxel ──────────
//
// La homografía que dibuja la capa (projectModelMatrix3D) lleva en su
// TERCERA FILA el w_clip = Z_cam/D (el cociente de la proyección en
// perspectiva). Para un PLANO, 1/Z_cam es AFÍN en las coordenadas de
// pantalla (la profundidad de un plano en perspectiva es lineal en la
// pantalla): por eso el z-buffer lleva 1/Z_cam y no Z_cam — con Z_cam el
// valor no sería afín en la pantalla y la interpolación lineal que hace el
// hardware con gl_Position.z lo deformaría.
//
// `invD` es 1/D, donde D es la distancia focal de la cámara en píxeles del
// mundo: la MISMA D de projectModelMatrix3D (halfH/tan(fov/2), con halfH =
// 540, el valor fijo de worldTransform).
struct LayerDepth3D {
    bool usable = false;   // el plano entero está delante de la cámara
    float uMin = 0.f;      // 1/Z_cam MAYOR (la capa más cerca)
    float uMax = 0.f;      // 1/Z_cam menor (la capa más lejos)
};

// El rango de 1/Z_cam de una capa 3D proyectada (`proj`: la homografía que
// consume compositor.vert). El rango se toma sobre el dominio COMPLETO de
// ajuste ([-1,1]²), que contiene al rectángulo que se dibuja (el
// contain-fit) → es conservador: una capa nunca queda fuera del rango de
// su bloque.
inline LayerDepth3D layerDepth3DRange(const Mat3& proj, float invD) {
    LayerDepth3D r;
    // La tercera fila de la homografía: w = m2·fx + m5·fy + m8.
    const float a = proj.m[2], b = proj.m[5], c = proj.m[8];
    const float wMin = c - std::fabs(a) - std::fabs(b);
    const float wMax = c + std::fabs(a) + std::fabs(b);
    if (wMin <= 1e-6f) return r;   // el plano toca o pasa la cámara: sin z-buffer
    r.usable = true;
    r.uMin = invD / wMax;   // 1/Z: la capa más lejos → el 1/Z más pequeño
    r.uMax = invD / wMin;
    return r;
}

// El mapeo de la profundidad de un BLOQUE de capas 3D al z-buffer.
// `base` y `width` dan el tramo que ocupa el bloque en el rango global:
// los bloques de más arriba (los últimos de la pila) reciben el tramo MÁS
// CERCANO, para que su prueba de profundidad pase siempre. Un bloque de
// capas 3D está siempre por delante del anterior: los separa una capa 2D
// (que se dibuja entre ellos en la pila).
//
// El valor es z = alpha + beta·u, con u = 1/Z_cam: z crece con la
// distancia, que es lo que espera el test de profundidad (gana el menor).
struct Depth3DMap {
    float alpha = 0.f;
    float beta = 0.f;
};
inline Depth3DMap depth3DMap(float uMin, float uMax, float base, float width) {
    const float span = uMax - uMin;
    if (!(span > 1e-12f)) return {base, 0.f};
    // El rango del bloque se deja con un margen respecto a los planos de
    // recorte (0 y 1): un vértice exactamente en el plano cercano hace que el
    // recortador introduzca vértices nuevos, y con ellos cambia (en un
    // Unified) la interpolación de la UV y el borde de la capa se mueve una
    // unidad de color.
    const float lo = 0.02f, hi = 0.98f;
    return {base + width * (lo + (hi - lo) * (uMax / span)), -width * (hi - lo) / span};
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
