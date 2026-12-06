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
    // Bloque 4: Tipo de luz (0=Puntual, 1=Foco/Spot, 2=Direccional, 3=Ambiente),
    // ángulo de cono para Spot (grados) e intensidad de luz de relleno opuesta (0..2).
    Property<float> lightType{0.f};
    Property<float> coneAngle{45.f};
    Property<float> coneFeather{50.f};     // 0..100 % suavidad del cono (After Effects)
    Property<float> fillIntensity{0.f};
    // Color RGB de la luz (After Effects Light Color, 0..1)
    Property<float> colorR{1.f}, colorG{0.98f}, colorB{0.95f};
    // Punto de interés de la luz (Spot / Parallel en After Effects)
    Property<float> poiX{0.f}, poiY{0.f}, poiZ{0.f};
    // Sombras proyectadas (After Effects Casts Shadows + Shadow Darkness 0..100%)
    Property<float> castsShadows{1.f};
    Property<float> shadowDarkness{72.f};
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

// Los coeficientes de 1/Z_cam como función AFÍN de la posición en pantalla.
//
// Para un PLANO, 1/Z_cam es afín en las coordenadas de pantalla (aunque no
// lo sea en las del plano): por eso el z-buffer lleva 1/Z_cam y no Z_cam ✓.
// Esta función da los tres coeficientes (a, b, c) de esa afín, para que el
// fragmento pueda saber la profundidad del punto del plano que se ve en cada
// píxel ✓.
//
// De ahí sale la MEZCLA EN EL ESPACIO DE LA CÁMARA (After Effects): una capa
// 3D con un modo de fusión distinto de Normal se mezcla como la ve la
// cámara, sin la deformación de la perspectiva ✓.
//
// LA FÓRMULA (exacta, no una aproximación por puntos):
//
//   El plano de la capa, en el espacio de la cámara, es Z = a·X + b·Y + c ✓.
//   La proyección da ndc_x = D·X/(halfW·Z) ✓, de donde
//       1/Z = (1 − a·halfW·ndc_x/D − b·halfH·ndc_y/D) / c ✓
//   que es AFÍN en la pantalla ✓.
//
// El plano se saca de la homografía: sus tres filas dan la posición de
// cámara de tres puntos del plano (fit = (0,0), (1,0), (0,1) ✓), y el plano
// es el que pasa por los tres ✓.
//
// (Ajustar la afín por tres puntos medidos NO vale: la inversión de la
// homografía es mal condicionada en los bordes de la pantalla ✗ y el error
// se nota — la prueba del núcleo lo destapó ✓.)
inline void cameraSpaceDepthCoeffs(const float homography[9], float depthInvD, float halfW, float halfH,
                                    float out[3]) {
    const float hw = halfW > 0.f ? halfW : 1.f;
    const float hh = halfH > 0.f ? halfH : 1.f;
    // La profundidad es D·(m[2]·fx + m[5]·fy + m[8]) ✓ (D = 1/depthInvD ✓).
    const float D = 1.f / (depthInvD > 1e-12f ? depthInvD : 1e-12f);

    // Los tres puntos del plano en el espacio de la cámara ✓ (en unidades del
    // mundo ✓: X_world = halfW·(m[0]·fx + m[3]·fy + m[6]) ✓).
    const float p0[3] = {hw * homography[6], -hh * homography[7], D * homography[8]};
    const float p1[3] = {hw * (homography[0] + homography[6]), -hh * (homography[1] + homography[7]),
                         D * (homography[2] + homography[8])};
    const float p2[3] = {hw * (homography[3] + homography[6]), -hh * (homography[4] + homography[7]),
                         D * (homography[5] + homography[8])};

    // La normal del plano: (p1−p0) × (p2−p0) ✓.
    const float e1[3] = {p1[0] - p0[0], p1[1] - p0[1], p1[2] - p0[2]};
    const float e2[3] = {p2[0] - p0[0], p2[1] - p0[1], p2[2] - p0[2]};
    float n[3] = {e1[1] * e2[2] - e1[2] * e2[1], e1[2] * e2[0] - e1[0] * e2[2],
                   e1[0] * e2[1] - e1[1] * e2[0]};
    // El plano: n·P + d = 0 ✓, con d = −n·p0 ✓.
    const float d = -(n[0] * p0[0] + n[1] * p0[1] + n[2] * p0[2]);
    if (std::fabs(n[2]) < 1e-9f) {
        // El plano es paralelo al eje de la cámara (no se puede normalizar):
        // se deja sin profundidad (la mezcla en cámara no aplica ✓).
        out[0] = 0.f; out[1] = 0.f; out[2] = 0.f;
        return;
    }
    // Z = a·X + b·Y + c ✓ (con el plano n·P + d = 0 → n.z·Z = −n.x·X − n.y·Y − d ✓).
    const float a = -n[0] / n[2];
    const float b = -n[1] / n[2];
    const float c = -d / n[2];
    if (std::fabs(c) < 1e-9f) {
        out[0] = 0.f; out[1] = 0.f; out[2] = 0.f;
        return;
    }
    // 1/Z = 1/c − (a·halfW·depthInvD/c)·ndc_x + (b·halfH·depthInvD/c)·ndc_y ✓.
    //
    // OJO con el signo de la Y: la pantalla crece hacia ABAJO y el mundo hacia
    // ARRIBA ✓, así que Y_world = −ndc_y·halfH·Z/D ✓ y el término sale con
    // el signo cambiado ✓ (la prueba del núcleo lo destapó ✓).
    out[0] = 1.f / c;
    out[1] = -a * hw * depthInvD / c;
    out[2] = b * hh * depthInvD / c;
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

    // Evaluación de la luz según tipo: 0=Puntual, 1=Foco (Spot), 2=Direccional, 3=Ambiente
    const int lType = std::clamp(int(std::lround(light.lightType.evaluate(t))), 0, 3);
    const float amb   = std::clamp(light.ambient.evaluate(t), 0.f, 1.f);
    const float inten = std::max(0.f, light.intensity.evaluate(t));

    if (lType == 3) {
        // Luz Ambiente pura: iluminación uniforme omnidireccional
        outShade = std::max(1e-4f, amb + (1.f - amb) * inten * 0.75f);
        outSpec = 0.f;
        return;
    }

    const float lpx = light.posX.evaluate(t);
    const float lpy = light.posY.evaluate(t);
    const float lpz = light.posZ.evaluate(t);

    float lx = (lType == 2) ? lpx : (lpx - px);
    float ly = (lType == 2) ? lpy : (lpy - py);
    float lz = (lType == 2) ? lpz : (lpz - pz);
    const float lLen = std::sqrt(lx * lx + ly * ly + lz * lz);
    if (lLen > 1e-6f) { lx /= lLen; ly /= lLen; lz /= lLen; }
    else { lx = 0.f; ly = 0.f; lz = -1.f; }

    float spotAtten = 1.f;
    if (lType == 1) {
        // Foco (Spot) apuntando desde la luz hacia su Punto de Interés (poiX, poiY, poiZ)
        const float dxAim = light.poiX.evaluate(t) - lpx;
        const float dyAim = light.poiY.evaluate(t) - lpy;
        const float dzAim = light.poiZ.evaluate(t) - lpz;
        const float aimLen = std::sqrt(dxAim * dxAim + dyAim * dyAim + dzAim * dzAim);
        if (aimLen > 1e-6f) {
            const float ax = dxAim / aimLen, ay = dyAim / aimLen, az = dzAim / aimLen;
            // Vector desde la luz al punto es (-lx, -ly, -lz)
            const float cosAng = std::clamp((-lx) * ax + (-ly) * ay + (-lz) * az, -1.f, 1.f);
            const float halfCone = std::clamp(light.coneAngle.evaluate(t), 5.f, 160.f) * 0.5f * deg2rad;
            const float feather = std::clamp(light.coneFeather.evaluate(t), 0.f, 100.f) / 100.f;
            const float cosOuter = std::cos(halfCone);
            const float cosInner = std::cos(halfCone * std::max(0.05f, 1.f - feather * 0.85f));
            const float denom = std::max(1e-4f, cosInner - cosOuter);
            const float u = std::clamp((cosAng - cosOuter) / denom, 0.f, 1.f);
            spotAtten = u * u * (3.f - 2.f * u);
        }
    }

    const float ndotl = std::max(0.f, nx * lx + ny * ly + nz * lz);
    // Luz de relleno / contraluz opuesta (estudio 2-point lighting)
    float fillContrib = 0.f;
    const float fillInt = std::max(0.f, light.fillIntensity.evaluate(t));
    if (fillInt > 1e-4f) {
        float fx = -lpx - px, fy = -lpy * 0.4f - py, fz = lpz - pz;
        const float fLen = std::sqrt(fx * fx + fy * fy + fz * fz);
        if (fLen > 1e-6f) { fx /= fLen; fy /= fLen; fz /= fLen; }
        fillContrib = std::max(0.f, nx * fx + ny * fy + nz * fz) * fillInt * 0.65f;
    }

    outShade = std::max(1e-4f, amb + (1.f - amb) * (inten * ndotl * spotAtten + fillContrib));

    const float specStrength = std::clamp(light.specular.evaluate(t), 0.f, 2.f);
    if (ndotl > 0.f && specStrength > 0.f && inten > 0.f && spotAtten > 0.f) {
        float hx = lx + vx, hy = ly + vy, hz = lz + vz;
        const float hLen = std::sqrt(hx * hx + hy * hy + hz * hz);
        if (hLen > 1e-6f) {
            hx /= hLen; hy /= hLen; hz /= hLen;
            const float ndoth = std::max(0.f, nx * hx + ny * hy + nz * hz);
            const float shin  = std::clamp(light.shininess.evaluate(t), 1.f, 256.f);
            outSpec = specStrength * inten * spotAtten * std::pow(ndoth, shin);
        }
    }
}

} // namespace dcore
