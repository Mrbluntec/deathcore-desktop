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
//   · el Z-BUFFER y la FUSIÓN 3D (la profundidad ordena las capas, pero no
//     hay oclusión ni mezcla de volumen ✓);
//   · las LUCES;
//   · el emparentado 3D (una capa 3D hija de otra 3D).
#include "transform3d.h"
#include "transform2d.h"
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
    // al punto de interés ✓ (si no hay punto, mira al eje +Z, como en AE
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
        // Mirar al punto de interés: se calcula el giro que lleva el eje +Z
        // de la cámara (su "adelante" ✓, ver la proyección) al vector
        // (poi − posición) ✓.
        const float dx = px - c.x, dy = py - c.y, dz = pz - c.z;
        const float len = std::sqrt(dx * dx + dy * dy + dz * dz);
        if (len < 1e-6f) return c;
        // El "adelante" de la cámara (su eje +Z en el mundo) = (dx, dy, dz)/len.
        const float fx = dx / len, fy = dy / len, fz = dz / len;
        // La rotación se compone como en AE: primero X (la elevación), luego
        // Y (el rumbo) y luego Z (el alabeo) ✓.
        //   Rx(p)·(0,0,1) = (0, −sin p, cos p)   → la altura: −sin p = fy
        //   Ry(y)·(0,−sin p,cos p) = (sin y·cos p, −sin p, cos y·cos p)
        // con cos p = r = √(fx²+fz²) → sin y = fx/r, cos y = fz/r ✓.
        const float r = std::sqrt(fx * fx + fz * fz);
        const float yaw = std::atan2(fx, fz);   // alrededor de Y
        const float pitch = std::atan2(-fy, r); // alrededor de X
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

// ── La cámara de la COMPOSICIÓN ───────────────────────────────────────────
// Cuando la línea de tiempo no tiene cámara propia, hay una implícita: la que
// coloca la escena de modo que una capa en z=0 se vea EXACTAMENTE como en 2D
// ✓ (el "test del ácido": si esto falla, la 3D no es una extensión de la 2D
// sino otra cosa).
//
// Su distancia sale del campo de visión: D = medioAlto / tan(fovY/2). Con la
// proyección p00 = f·aspect, p11 = −f (f = 1/tan(fovY/2)), el punto (x, y, 0)
// sale en NDC (x/medioAncho, −y/medioAlto) ✓: la misma cuenta que hace la
// ruta 2D.
inline Camera3D compositionCamera(float halfH, float fovY = 50.f) {
    Camera3D c;
    c.x = 0.f; c.y = 0.f;
    c.fovY = fovY;
    const float rad = fovY * 0.5f * 3.14159265358979f / 180.f;
    c.z = -(halfH / std::tan(rad));
    return c;
}

// La matriz 4×4 del modelo de una capa 3D: su posición (2D y 3D), su escala
// y su orientación.
//
// TODO EL MUNDO es en píxeles del lienzo, con la Y hacia ARRIBA ✓ (el 2D
// trabaja en NDC con la Y hacia abajo; por eso los signos se invierten).
//
// `halfW`/`halfH`: la mitad del lienzo en píxeles (para pasar la posición 2D
// de NDC a píxeles ✓). `rot2d` viene en RADIANES y es el giro de la capa en
// el plano de la pantalla (horario ✓, como en After Effects); `ax`/`ay` son el
// ancla en NDC (1 = la mitad del lienzo ✓, como en el 2D).
//
// El orden es el de After Effects: el giro 2D y la escala están en el PLANO
// de la capa (lo más interno) y la orientación 3D se aplica encima ✓.
inline Mat4 layerModelMatrix(const Layer3D& l, TimeUs t,
                      float px, float py, float sx, float sy, float rot2d,
                      float ax, float ay, float halfW, float halfH) {
    const float deg2rad = 3.14159265358979f / 180.f;
    // El pivote (el ancla) en píxeles del mundo. El ancla 2D va en NDC y la Y
    // del mundo va hacia arriba ✓.
    const float pivotX = ax * halfW;
    const float pivotY = -ay * halfH;
    // El giro 2D (horario en pantalla) es, en el mundo (Y hacia arriba, mano
    // derecha), un giro de −θ ✓. OJO: se aplica COMO UN GIRO PROPIO (lo más
    // interno, en el plano de la capa), no sumando ángulos al Z 3D: con X o Y
    // distintos de cero, las dos cosas no son lo mismo ✓.
    const Mat4 r2d = mat4RotZ(-rot2d);
    // La orientación 3D: primero X, luego Y, luego Z (el orden de AE ✓).
    const Quat q = quatFromEuler(l.rotX.evaluate(t) * deg2rad,
                                 l.rotY.evaluate(t) * deg2rad,
                                 l.rotZ.evaluate(t) * deg2rad);
    const Mat4 r3d = mat4FromQuat(q);
    // La escala (la 2D y la de la capa).
    Mat4 s = mat4Scale(sx, sy, 1.f);
    // El pivote: el giro y la escala ocurren ALREDEDOR del ancla ✓ (el mismo
    // truco que el 2D: t + a − L·a).
    const Mat4 pivot = mat4Translation(-pivotX, -pivotY, -l.anchorZ.evaluate(t));
    const Mat4 local = mat4Mul(r2d, mat4Mul(s, pivot));
    const Mat4 oriented = mat4Mul(r3d, local);
    // La posición: la 2D (NDC → píxeles) más la profundidad. El ancla se
    // suma al desplazamiento (igual que en el 2D: la posición es la del
    // ancla ✓).
    const float x = px * halfW + pivotX;
    const float y = -py * halfH + pivotY;   // la Y del mundo va hacia arriba ✓
    return mat4Mul(mat4Translation(x, y, l.posZ.evaluate(t)), oriented);
}

// La homografía 3×3 que lleva el PLANO de la capa (píxeles locales, con la Y
// hacia arriba) al NDC de la pantalla. Es el resultado de encadenar la cámara
// (vista + proyección) con la matriz del modelo ✓.
//
// Como el plano de la capa es un plano, el mapa al plano de la pantalla es
// una transformación proyectiva: cabe en una 3×3 (la "homografía") ✓. El
// shader la aplica al quad y divide por la tercera componente (la
// profundidad) ✓.
inline Mat3 layerHomography(const Mat4& model, const Camera3D& cam,
                            float halfW, float halfH) {
    const Mat4 pv = mat4Mul(cam.projection(halfH / halfW), cam.view());
    const Mat4 pvm = mat4Mul(pv, model);
    // Las filas 0, 1 y 3 del 4×4 (x_clip, y_clip, w) contra las columnas 0, 1
    // y 3 (x, y, 1) → la homografía 3×3 ✓ (column-major, como Mat3 ✓).
    Mat3 h = Mat3::identity();
    h.m[0] = pvm.at(0, 0); h.m[1] = pvm.at(0, 1); h.m[2] = pvm.at(0, 3);
    h.m[3] = pvm.at(1, 0); h.m[4] = pvm.at(1, 1); h.m[5] = pvm.at(1, 3);
    h.m[6] = pvm.at(3, 0); h.m[7] = pvm.at(3, 1); h.m[8] = pvm.at(3, 3);
    return h;
}

// La profundidad de una capa en el espacio de la CÁMARA: cuánto está de
// lejos. Sirve para ORDENAR las capas 3D (las más lejos, detrás ✓).
//
// Se mide desde el MODELO de la capa (su matriz 4×4): la posición de la
// capa es la columna de traslación del modelo (su ancla ✓ — el mismo punto
// que en el 2D es la «posición» de la capa).
//
// Con la cámara mirando al punto de interés, la profundidad es la
// proyección del vector (capa − cámara) sobre el eje de la vista ✓.
//
// La cámara se recibe YA CALCULADA (la misma que se usa para proyectar ✓):
// si no, cada capa calcularía la suya y la profundidad no compararía con la
// imagen que se dibuja.
inline float layerDepth(const Mat4& model, const Camera3D& c) {
    // La posición de la capa en el mundo: la columna de traslación ✓.
    const float dx = model.at(3, 0) - c.x;
    const float dy = model.at(3, 1) - c.y;
    const float dz = model.at(3, 2) - c.z;
    // El eje de la vista: hacia donde mira la cámara (su +Z ✓).
    // OJO: aquí va SOLO la ROTACIÓN de la cámara (el vector ya es relativo
    // a la cámara ✓): si se aplicara la matriz de vista entera, la
    // traducción sumaría la posición otra vez ✗.
    const Mat4 rot = mat4FromQuat(c.rot);
    float vx, vy, vz;
    mat4MulPoint(rot, dx, dy, dz, vx, vy, vz);
    // En el espacio de la cámara, lo que está más lejos tiene Z más POSITIVO
    // (la cámara mira hacia su +Z ✓ — la misma convención que la
    // proyección, donde w = z). La profundidad = vz ✓.
    return vz;
}

// La cámara que ve la composición: la del proyecto si tiene una activada, o
// la IMPLÍCITA (compositionCamera ✓), que reproduce el 2D exactamente.
//
// Se calcula UNA vez por fotograma: si cada capa calcularía la suya, la
// profundidad no compararía con la imagen que se dibuja ✓.
inline Camera3D effectiveCamera(const Camera3DData& cam, TimeUs t, float halfH) {
    return cam.enabled ? cam.camera(t) : compositionCamera(halfH);
}

} // namespace dcore
