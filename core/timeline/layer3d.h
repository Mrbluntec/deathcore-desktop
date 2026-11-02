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
#include <algorithm>
#include <cmath>
#include <string>

namespace dcore {

// La CÁMARA de la composición (en After Effects es una capa más, de tipo
// "Cámara"). Vive en dos sitios: la línea de tiempo (legacy, una sola por
// composición, la de los proyectos anteriores ✓) y DENTRO de un clip con
// papel de cámara (fase B1: Clip::cam en clip.h, en pistas de tipo
// TrackType::Camera ✓). Las capas de cámara mandan sobre la de la línea de
// tiempo cuando cubren el instante (ver activeCamera3D en transform_world.h).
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
    // PROFUNDIDAD DE CAMPO (Camera Options de After Effects; matemática de
    // EffectCraft, crates/render/src/three_d/camera.rs: Dof::coc). Las capas
    // 3D se desenfocan según su distancia al plano de foco.
    //   dofFocus: distancia de la cámara al plano enfocado (px del mundo).
    //   dofAperture: diámetro de la apertura (px); dofBlur: nivel en %.
    //   irisSides: 0 = disco, 3..10 = polígono; irisRotation en grados.
    bool dofEnabled = false;
    int irisSides = 0;
    Property<float> dofFocus{1000.f}, dofAperture{25.f}, dofBlur{100.f}, irisRotation{0.f};
    // Diámetro del círculo de confusión (px del mundo) de un punto a la
    // profundidad de cámara z: apertura · |z − foco| / z · nivel.
    float circleOfConfusion(float z, TimeUs t) const {
        const float focus = dofFocus.evaluate(t);
        if (!dofEnabled || z <= 1e-3f || focus <= 0.f) return 0.f;
        return std::max(0.f, dofAperture.evaluate(t)) * std::fabs(z - focus) / z *
               std::max(0.f, dofBlur.evaluate(t)) / 100.f;
    }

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

// Nombre de propiedad de cámara → Property (la tabla ÚNICA de los nombres de
// cámara, la que comparten las órdenes de edición (set_camera ✓), las capas
// de cámara (los mismos nombres, sobre su propio dato ✓) y el guardado).
//   clampVal: si no es nulo, recibe el RANGO del parámetro ya aplicado al
//   valor que el caller traía (el caller lo pasa por referencia y lo usa).
// Los nombres son los de After Effects por su papel: pos/poi/rot/fov/dof.
inline Property<float>* camera3DPropByName(Camera3DData& cam, const std::string& prop, float* clampVal = nullptr) {
    if (prop == "pos_x") return &cam.posX;
    if (prop == "pos_y") return &cam.posY;
    if (prop == "pos_z") return &cam.posZ;
    if (prop == "poi_x") return &cam.poiX;
    if (prop == "poi_y") return &cam.poiY;
    if (prop == "poi_z") return &cam.poiZ;
    if (prop == "rot_x") return &cam.rotX;
    if (prop == "rot_y") return &cam.rotY;
    if (prop == "rot_z") return &cam.rotZ;
    if (prop == "fov") {
        if (clampVal) *clampVal = std::clamp(*clampVal, 5.f, 160.f);
        return &cam.fov;
    }
    // La profundidad de campo (ver Camera3DData).
    if (prop == "dof_focus") {
        if (clampVal) *clampVal = std::clamp(*clampVal, 1.f, 100000.f);
        return &cam.dofFocus;
    }
    if (prop == "dof_aperture") {
        if (clampVal) *clampVal = std::clamp(*clampVal, 0.f, 2000.f);
        return &cam.dofAperture;
    }
    if (prop == "dof_blur") {
        if (clampVal) *clampVal = std::clamp(*clampVal, 0.f, 1000.f);
        return &cam.dofBlur;
    }
    if (prop == "iris_rotation") return &cam.irisRotation;
    return nullptr;
}

// Lo que hace a una capa 3D. Vive en el Clip (core/timeline/clip.h ✓).
struct Layer3D {
    bool is3D = false;
    bool acceptLights = true;   // recibir luz 3D cuando tl.light.enabled está activo ✓
    // La profundidad, en píxeles del lienzo (positivo = más lejos ✓).
    Property<float> posZ{0.f};
    // La orientación, en GRADOS (la interfaz ✓).
    Property<float> rotX{0.f}, rotY{0.f}, rotZ{0.f};
    // El ancla 3D: el pivote de la rotación en Z (en píxeles, sobre el
    // centro de la capa).
    Property<float> anchorZ{0.f};
};

// La LUZ 3D de la composición (punto de luz con luz ambiente, difusa de
// Lambert y brillo especular Blinn-Phong sobre la normal del plano 3D ✓).
struct Light3DData {
    bool enabled = false;
    // La posición de la luz en píxeles del lienzo (el origen en el centro ✓).
    Property<float> posX{400.f}, posY{-400.f}, posZ{-800.f};
    // Intensidad (0..2), luz ambiente (0..1) y reflejo especular (0..1).
    Property<float> intensity{1.f};
    Property<float> ambient{0.35f};
    Property<float> specular{0.25f};
    Property<float> shininess{32.f};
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
    // El giro 2D alrededor de Z (el que ya usa la capa) se suma al giro 3D
    // de Z: los dos giran sobre el mismo eje ✓.
    const Quat q = quatFromEuler(l.rotX.evaluate(t) * deg2rad,
                                l.rotY.evaluate(t) * deg2rad,
                                (l.rotZ.evaluate(t) + rot2d / deg2rad) * deg2rad);
    const Mat4 rs = mat4Mul(mat4FromQuat(q), mat4Scale(sx, sy, 1.f));
    // La posición: la 2D (NDC → píxeles) más la profundidad.
    const float x = px * halfW;
    const float y = -py * halfH;   // la Y del mundo va hacia arriba ✓
    const float z = l.posZ.evaluate(t);
    // El pivote 3D (ax, ay en fracción del lienzo; anchorZ en píxeles):
    // se traslada al pivote, se escala/gira y se vuelve del pivote ✓.
    const float ancX = ax * halfW;
    const float ancY = -ay * halfH;
    const float ancZ = l.anchorZ.evaluate(t);
    if (ancX != 0.f || ancY != 0.f || ancZ != 0.f) {
        const Mat4 pre = mat4Translation(-ancX, -ancY, -ancZ);
        const Mat4 post = mat4Translation(x + ancX, y + ancY, z + ancZ);
        return mat4Mul(post, mat4Mul(rs, pre));
    }
    return mat4Mul(mat4Translation(x, y, z), rs);
}

// Proyecta un plano 3D (con su matriz de modelo 4×4 en píxeles del mundo) a la
// homografía 3×3 en columnas (`out[9]`, mismo orden que `Mat3`) que consume
// `shaders/compositor.vert`:
//   [x_clip, y_clip, w_clip]^T = H · [fit_x, fit_y, 1]^T
// Con una capa en Z = 0 sin giro 3D y la cámara por defecto, `w_clip = 1` y la
// matriz coincide con el transform 2D de siempre (la capa no salta al activar
// el interruptor 3D ✓).
inline void projectModelMatrix3D(const Mat4& model, float halfW, float halfH,
                                 const Camera3DData& cam, TimeUs t, float out[9]) {
    const float deg2rad = 3.14159265358979f / 180.f;
    const float hw = std::max(1.f, halfW);
    const float hh = std::max(1.f, halfH);
    const float fovY = std::clamp(cam.fov.evaluate(t), 5.f, 160.f);
    // Distancia focal en píxeles: a Z_c = D, un píxel del mundo ocupa un píxel
    // del lienzo (escala 1:1 en el plano Z = 0 ✓).
    const float D = hh / std::tan(fovY * 0.5f * deg2rad);

    // Base ortonormal de la cámara en el mundo: Right (+X pantalla), Up (+Y
    // arriba) y Forward (+Z hacia el fondo de la escena).
    float cx = 0.f, cy = 0.f, cz = -D;
    float rRight[3] = {1.f, 0.f, 0.f};
    float rUp[3]    = {0.f, 1.f, 0.f};
    float rFwd[3]   = {0.f, 0.f, 1.f};
    if (cam.enabled) {
        const Camera3D c = cam.camera(t);
        cx = c.x; cy = c.y; cz = c.z;
        const Mat4 R = mat4FromQuat(c.rot);
        // En `Camera3D`, el frente de la cámara es su eje −Z llevado al mundo,
        // el arriba es +Y y la derecha vista desde la cámara es −X.
        rRight[0] = -R.at(0, 0); rRight[1] = -R.at(0, 1); rRight[2] = -R.at(0, 2);
        rUp[0]    =  R.at(1, 0); rUp[1]    =  R.at(1, 1); rUp[2]    =  R.at(1, 2);
        rFwd[0]   = -R.at(2, 0); rFwd[1]   = -R.at(2, 1); rFwd[2]   = -R.at(2, 2);
    }

    // En `compositor.vert`, `fit` va en [-1, 1] con +X a la derecha y +Y hacia
    // abajo: p_local = (fit_x * hw, -fit_y * hh, 0, 1).
    const float U[3] = {model.at(0, 0) * hw,  model.at(0, 1) * hw,  model.at(0, 2) * hw};
    const float V[3] = {-model.at(1, 0) * hh, -model.at(1, 1) * hh, -model.at(1, 2) * hh};
    const float P[3] = {model.at(3, 0) - cx,  model.at(3, 1) - cy,  model.at(3, 2) - cz};

    auto dot3 = [](const float a[3], const float b[3]) {
        return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
    };

    // Columna 0 (multiplica fit_x)
    out[0] =  dot3(U, rRight) / hw;
    out[1] = -dot3(U, rUp)    / hh;
    out[2] =  dot3(U, rFwd)   / D;
    // Columna 1 (multiplica fit_y)
    out[3] =  dot3(V, rRight) / hw;
    out[4] = -dot3(V, rUp)    / hh;
    out[5] =  dot3(V, rFwd)   / D;
    // Columna 2 (término independiente)
    out[6] =  dot3(P, rRight) / hw;
    out[7] = -dot3(P, rUp)    / hh;
    out[8] =  dot3(P, rFwd)   / D;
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

// Sombreado 3D (Lambert + Blinn-Phong) de un plano 3D con matriz de modelo
// `model` (en píxeles del mundo), cámara `cam` y luz puntual `light`.
// Si la luz está apagada, devuelve `outShade = 0` (el compositor no toca el
// color de la capa ✓).
inline void layer3DLighting(const Mat4& model, const Camera3DData& cam,
                            const Light3DData& light, TimeUs t, float halfH,
                            float& outShade, float& outSpec) {
    outShade = 0.f;
    outSpec  = 0.f;
    if (!light.enabled) return;

    // Tangentes del plano en el mundo (columnas 0 y 1 de `model`) y normal N = Ty × Tx
    // (para la identidad, Tx=(1,0,0), Ty=(0,1,0) → N=(0,0,−1), mirando hacia la cámara ✓).
    const float tx0 = model.at(0, 0), tx1 = model.at(0, 1), tx2 = model.at(0, 2);
    const float ty0 = model.at(1, 0), ty1 = model.at(1, 1), ty2 = model.at(1, 2);
    float nx = ty1 * tx2 - ty2 * tx1;
    float ny = ty2 * tx0 - ty0 * tx2;
    float nz = ty0 * tx1 - ty1 * tx0;
    const float nLen = std::sqrt(nx * nx + ny * ny + nz * nz);
    if (nLen < 1e-6f) { outShade = 1.f; return; }
    nx /= nLen; ny /= nLen; nz /= nLen;

    // Centro del plano en el mundo.
    const float px = model.at(3, 0), py = model.at(3, 1), pz = model.at(3, 2);

    // Posición del observador (cámara activa o cámara por defecto a −D).
    const float deg2rad = 3.14159265358979f / 180.f;
    const float fovY = std::clamp(cam.fov.evaluate(t), 5.f, 160.f);
    const float D = std::max(1.f, halfH) / std::tan(fovY * 0.5f * deg2rad);
    float cx = 0.f, cy = 0.f, cz = -D;
    if (cam.enabled) {
        const Camera3D c = cam.camera(t);
        cx = c.x; cy = c.y; cz = c.z;
    }
    float vx = cx - px, vy = cy - py, vz = cz - pz;
    const float vLen = std::sqrt(vx * vx + vy * vy + vz * vz);
    if (vLen > 1e-6f) { vx /= vLen; vy /= vLen; vz /= vLen; }
    else { vx = 0.f; vy = 0.f; vz = -1.f; }

    // Plano de dos caras (como en After Effects): la cara visible mira al observador.
    if (nx * vx + ny * vy + nz * vz < 0.f) { nx = -nx; ny = -ny; nz = -nz; }

    // Vector hacia la luz puntual.
    float lx = light.posX.evaluate(t) - px;
    float ly = light.posY.evaluate(t) - py;
    float lz = light.posZ.evaluate(t) - pz;
    const float lLen = std::sqrt(lx * lx + ly * ly + lz * lz);
    if (lLen > 1e-6f) { lx /= lLen; ly /= lLen; lz /= lLen; }
    else { lx = 0.f; ly = 0.f; lz = -1.f; }

    const float ndotl = std::max(0.f, nx * lx + ny * ly + nz * lz);
    const float amb   = std::clamp(light.ambient.evaluate(t), 0.f, 1.f);
    const float inten = std::max(0.f, light.intensity.evaluate(t));
    outShade = std::max(1e-4f, amb + (1.f - amb) * inten * ndotl);

    const float specStrength = std::clamp(light.specular.evaluate(t), 0.f, 2.f);
    if (ndotl > 0.f && specStrength > 0.f && inten > 0.f) {
        float hx = lx + vx, hy = ly + vy, hz = lz + vz;
        const float hLen = std::sqrt(hx * hx + hy * hy + hz * hz);
        if (hLen > 1e-6f) {
            hx /= hLen; hy /= hLen; hz /= hLen;
            const float ndoth = std::max(0.f, nx * hx + ny * hy + nz * hz);
            const float shin  = std::clamp(light.shininess.evaluate(t), 1.f, 256.f);
            outSpec = specStrength * inten * std::pow(ndoth, shin);
        }
    }
}

} // namespace dcore
