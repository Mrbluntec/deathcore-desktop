#pragma once
// NÚCLEO · La capa 3D y la cámara de la composición.
//
// Esto es el SISTEMA 3D de After Effects, en su parte de DATOS: qué es una
// capa 3D (su posición en Z y su orientación en los tres ejes) y qué es la
// cámara (dónde está, hacia dónde mira y su campo de visión).
//
// La matemática (las matrices 4×4, los cuaterniones y la cámara en
// perspectiva) ya estaba verificada contra EffectCraft en
// core/timeline/transform3d.h ✓. Aquí vive lo que falta: el modelo.
//
// LO QUE TODAVÍA NO HAY (y está anotado en PLAN.md):
//   · la PROYECCIÓN en el compositor (el shader 3D y el z-buffer): de
//     momento la cámara solo ordena las capas por su profundidad ✓;
//   · las LUCES y la fusión 3D;
//   · el emparentado 3D (una capa 3D hija de otra 3D).
#include "transform3d.h"
#include "property.h"
#include "../time/time.h"
#include <cmath>

namespace dcore {

// La CÁMARA de la composición (en After Effects es una capa más, de tipo
// "Cámara"). Se guarda en la línea de tiempo (una sola por composición ✓).
struct Camera3DData {
    bool enabled = false;
    // La posición, en píxeles del lienzo (el origen en el centro ✓).
    Property<float> posX{0.f}, posY{0.f}, posZ{-1000.f};
    // La orientación, en GRADOS (como en la interfaz ✓).
    Property<float> rotX{0.f}, rotY{0.f}, rotZ{0.f};
    // El PUNTO DE INTERÉS: hacia dónde mira la cámara (como en After Effects
    // ✓). Si está en el origen, la cámara mira hacia el centro de la
    // composición.
    Property<float> poiX{0.f}, poiY{0.f}, poiZ{0.f};
    // El campo de visión vertical, en grados.
    Property<float> fov{50.f};

    // La cámara matemática en el instante `t`. La orientación sale de mirar
    // al punto de interés ✓ (si no hay punto, mira al eje −Z, como en AE
    // cuando la cámara no está emparentada a nada ✓).
    Camera3D camera(TimeUs t) const {
        Camera3D c;
        c.x = posX.evaluate(t);
        c.y = posY.evaluate(t);
        c.z = posZ.evaluate(t);
        c.fovY = fov.evaluate(t);
        const float px = poiX.evaluate(t), py = poiY.evaluate(t), pz = poiZ.evaluate(t);
        const float dz0 = pz - c.z;
        if (px == c.x && py == c.y && dz0 == 0.f) {
            // El punto de interés está EN la cámara: la orientación sale de
            // los ejes (en grados → radianes ✓).
            c.rot = quatFromEuler(rotX.evaluate(t) * 3.14159265358979f / 180.f,
                                  rotY.evaluate(t) * 3.14159265358979f / 180.f,
                                  rotZ.evaluate(t) * 3.14159265358979f / 180.f);
            return c;
        }
        // Mirar al punto de interés: se calcula el giro que lleva el eje −Z
        // de la cámara al vector (poi − posición) ✓.
        const float dx = px - c.x, dy = py - c.y, dz = pz - c.z;
        const float len = std::sqrt(dx * dx + dy * dy + dz * dz);
        if (len < 1e-6f) return c;
        // El eje −Z de la cámara (hacia donde mira) = (dx, dy, dz)/len.
        const float fx = dx / len, fy = dy / len, fz = dz / len;
        // Con la convención de la cámara (el eje Z hacia el observador), el
        // "adelante" es −Z:  rotZ * (π) aplica el giro de 180° sobre Z.
        // La rotación que lleva (0,0,−1) a (fx,fy,fz) se compone con el giro
        // sobre Y (que lleva −Z a la horizontal) y sobre X (la elevación) ✓.
        // El giro sobre Y que lleva el −Z de la cámara al vector del punto
        // de interés: con la convención de la mano derecha, un giro de θ
        // lleva (0,0,−1) a (−sinθ, 0, −cosθ) → θ = atan2(−fx, −fz) ✓.
        const float yaw = std::atan2(-fx, -fz);            // alrededor de Y
        const float pitch = std::atan2(fy, std::sqrt(fx * fx + fz * fz));  // alrededor de X
        c.rot = quatFromEuler(pitch, yaw, rotZ.evaluate(t) * 3.14159265358979f / 180.f);
        return c;
    }
};

// Lo que hace a una capa 3D. Vive en el Clip (core/timeline/clip.h ✓).
struct Layer3D {
    bool is3D = false;
    // La profundidad, en píxeles del lienzo (positivo = más lejos ✓).
    Property<float> posZ{0.f};
    // La orientación, en GRADOS (la interfaz ✓).
    Property<float> rotX{0.f}, rotY{0.f}, rotZ{0.f};
    // El ancla 3D: el pivote de la rotación en Z (en píxeles, sobre el
    // centro de la capa).
    Property<float> anchorZ{0.f};
};

// La matriz 4×4 del modelo de una capa 3D: su posición (2D y 3D), su escala
// y su orientación.
//
// `halfW`/`halfH`: la mitad del lienzo en píxeles (para pasar la posición 2D
// de NDC a píxeles ✓). La rotación 2D (alrededor de Z) y la 3D se componen:
// primero X, luego Y, luego Z (el orden de After Effects ✓).
inline Mat4 layerModelMatrix(const Layer3D& l, TimeUs t,
                      float px, float py, float sx, float sy, float rot2d,
                      float ax, float ay, float halfW, float halfH) {
    const float deg2rad = 3.14159265358979f / 180.f;
    Mat4 m = Mat4::identity();
    // El giro 2D alrededor de Z (el que ya usa la capa) se suma al giro 3D
    // de Z: los dos giran sobre el mismo eje ✓.
    const Quat q = quatFromEuler(l.rotX.evaluate(t) * deg2rad,
                                l.rotY.evaluate(t) * deg2rad,
                                (l.rotZ.evaluate(t) + rot2d / deg2rad) * deg2rad);
    Mat4 r = mat4FromQuat(q);
    // La escala (la 2D y la de la capa).
    r.at(0, 0) *= sx;
    r.at(1, 1) *= sy;
    // La posición: la 2D (NDC → píxeles) más la profundidad.
    const float x = px * halfW;
    const float y = -py * halfH;   // la Y del mundo va hacia arriba ✓
    m = mat4Mul(m, r);
    Mat4 t2 = mat4Translation(x, y, l.posZ.evaluate(t));
    return mat4Mul(t2, m);
}

// La profundidad de una capa en el espacio de la CÁMARA: cuánto está de
// lejos. Sirve para ORDENAR las capas 3D (las más lejos, detrás ✓).
//
// Con la cámara mirando al punto de interés, la profundidad es la
// proyección del vector (capa − cámara) sobre el eje de la vista ✓.
inline float layerDepth(const Layer3D& l, TimeUs t,
                 float px, float py, float halfW, float halfH,
                 const Camera3DData& cam) {
    if (!l.is3D) return 0.f;
    const Camera3D c = cam.camera(t);
    const float dx = px * halfW - c.x;
    const float dy = -py * halfH - c.y;
    const float dz = l.posZ.evaluate(t) - c.z;
    // El eje de la vista: hacia donde mira la cámara (el −Z de su espacio).
    // OJO: aquí va SOLO la ROTACIÓN de la cámara (el vector ya es relativo
    // a la cámara ✓): si se aplicara la matriz de vista entera, la
    // traducción sumaría la posición otra vez ✗.
    const Mat4 rot = mat4FromQuat(c.rot);
    float vx, vy, vz;
    mat4MulPoint(rot, dx, dy, dz, vx, vy, vz);
    // En el espacio de la cámara, lo que está más lejos tiene Z más NEGATIVO
    // (la cámara mira hacia −Z ✓). La profundidad = −vz ✓.
    return -vz;
}

} // namespace dcore
