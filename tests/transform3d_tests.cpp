// Deathcore Studio · La matemática 3D del compositor (Fase 3).
//
// Esto NO es el 3D entero (cámaras, orden por profundidad, luces, fusión 3D):
// es la MATEMÁTICA sobre la que se monta ese sistema. Se prueba aparte porque
// es donde se concentran los errores silenciosos: una matriz transpuesta o un
// cuaternión sin normalizar no dan ninguna alarma, dan una imagen que gira
// al revés.
//
// Lo que se comprueba:
//   · las matrices 4×4 en columnas multiplican como deben (M·N ≠ N·M y el
//     orden importa);
//   · los giros por eje son los de la mano derecha y giran el punto que
//     corresponde;
//   · un cuaternión unitario da la misma matriz que su giro por ejes;
//   · la interpolación de cuaterniones no da la vuelta larga (de 179° a −179°);
//   · la cámara: un punto en el centro de la vista queda en el centro, y la
//     profundidad sale en el rango 0..1 de Vulkan.
#include "core/timeline/transform3d.h"
#include "core/timeline/layer3d.h"
#include "core/timeline/transform_world.h"
#include <cmath>
#include <cstdio>
#include <string>

using namespace dcore;

namespace {
int g_fail = 0;
int g_checks = 0;

void check(bool ok, const char* what) {
    ++g_checks;
    if (ok) return;
    ++g_fail;
    std::printf("[FALLO] %s\n", what);
}

void near(double got, double want, double tol, const char* what) {
    ++g_checks;
    if (std::fabs(got - want) <= tol) return;
    ++g_fail;
    std::printf("[FALLO] %s (obtenido %.6f, esperado %.6f +- %.6f)\n", what, got, want, tol);
}

constexpr double kPi = 3.14159265358979;
} // namespace

// La profundidad EXACTA de un punto de la pantalla: se invierte la
// homografía (de la pantalla al plano) y se lee su tercera fila.
//
// El sistema (con kx, ky los factores de "contain" del quad):
//     ndc_x·(h2·fx + h5·fy + h8) = h0·fx + h3·fy + h6
//     ndc_y·(h2·fx + h5·fy + h8) = h1·fx + h4·fy + h7
// → un 2×2 en (fx, fy) ✓.
static double exactInvZ(const float h[9], float ndcX, float ndcY, float depthInvD) {
    const float a0 = h[0] - ndcX * h[2];
    const float a1 = h[3] - ndcX * h[5];
    const float b0 = h[1] - ndcY * h[2];
    const float b1 = h[4] - ndcY * h[5];
    const float c0 = ndcX * h[8] - h[6];
    const float c1 = ndcY * h[8] - h[7];
    const float det = a0 * b1 - a1 * b0;
    if (std::fabs(det) < 1e-9) return 0.0;
    const float fx = (c0 * b1 - a1 * c1) / det;
    const float fy = (a0 * c1 - c0 * b0) / det;
    const float tz = h[2] * fx + h[5] * fy + h[8];
    return depthInvD / tz;   // 1/Z_cam ✓
}

int main() {
    // ── la identidad y el producto ─────────────────────────────────────
    {
        const Mat4 i = Mat4::identity();
        float x = 0, y = 0, z = 0;
        mat4MulPoint(i, 3, 4, 5, x, y, z);
        near(x, 3, 1e-6, "la identidad no mueve el punto (x)");
        near(y, 4, 1e-6, "la identidad no mueve el punto (y)");
        near(z, 5, 1e-6, "la identidad no mueve el punto (z)");

        // Trasladar y escalar.
        const Mat4 t = mat4Mul(mat4Scale(2, 3, 4), mat4Translation(1, 0, 0));
        mat4MulPoint(t, 1, 1, 1, x, y, z);
        near(x, 4, 1e-5, "escalar y trasladar (x)");   // (1+1)*2
        near(y, 3, 1e-5, "escalar y trasladar (y)");
        near(z, 4, 1e-5, "escalar y trasladar (z)");

        // El orden importa: A·B no es B·A.
        const Mat4 a = mat4Translation(1, 0, 0);
        const Mat4 b = mat4Scale(2, 2, 2);
        mat4MulPoint(mat4Mul(a, b), 0, 0, 0, x, y, z);
        const double primera = x;
        mat4MulPoint(mat4Mul(b, a), 0, 0, 0, x, y, z);
        check(std::fabs(primera - x) > 1e-6, "el orden de las matrices importa");
    }

    // ── los giros por eje ─────────────────────────────────────────────
    {
        // Un giro de 90° alrededor de Z lleva el eje X al eje Y.
        float x = 0, y = 0, z = 0;
        mat4MulPoint(mat4RotZ(kPi / 2), 1, 0, 0, x, y, z);
        near(x, 0, 1e-5, "giro en Z: la X se va a la Y (x)");
        near(y, 1, 1e-5, "giro en Z: la X se va a la Y (y)");

        // Un giro de 90° alrededor de X lleva el eje Y al eje Z.
        mat4MulPoint(mat4RotX(kPi / 2), 0, 1, 0, x, y, z);
        near(y, 0, 1e-5, "giro en X: la Y se va a la Z (y)");
        near(z, 1, 1e-5, "giro en X: la Y se va a la Z (z)");

        // Un giro de 90° alrededor de Y lleva el eje Z al eje X.
        mat4MulPoint(mat4RotY(kPi / 2), 0, 0, 1, x, y, z);
        near(z, 0, 1e-5, "giro en Y: la Z se va a la X (z)");
        near(x, 1, 1e-5, "giro en Y: la Z se va a la X (x)");

        // El giro conserva la longitud.
        mat4MulPoint(mat4RotY(0.7f), 3, 4, 5, x, y, z);
        near(std::sqrt(x*x + y*y + z*z), std::sqrt(50.0), 1e-4, "el giro conserva la longitud");
    }

    // ── los cuaterniones ─────────────────────────────────────────────
    {
        // Un cuaternión unitario da la misma matriz que su giro por ejes.
        const Quat q = Quat::fromAxisAngle(0, 1, 0, kPi / 2);
        const Mat4 mq = mat4FromQuat(q);
        const Mat4 me = mat4RotY(kPi / 2);
        float x = 0, y = 0, z = 0, x2 = 0, y2 = 0, z2 = 0;
        mat4MulPoint(mq, 0, 0, 1, x, y, z);
        mat4MulPoint(me, 0, 0, 1, x2, y2, z2);
        near(x, x2, 1e-5, "el cuaternión coincide con el giro en Y (x)");
        near(z, z2, 1e-5, "el cuaternión coincide con el giro en Y (z)");

        // q y −q son el mismo giro.
        const Quat neg{-q.w, -q.x, -q.y, -q.z};
        const Mat4 mn = mat4FromQuat(neg);
        mat4MulPoint(mn, 0, 0, 1, x2, y2, z2);
        near(x2, x, 1e-5, "q y −q son el mismo giro");
        near(z2, z, 1e-5, "q y −q son el mismo giro (z)");

        // La interpolación entre 179° y −179° da el camino CORTO (no la vuelta
        // larga de 358°). Es el motivo de usar cuaterniones.
        const Quat a = Quat::fromAxisAngle(0, 0, 1, 179 * kPi / 180.0);
        const Quat b = Quat::fromAxisAngle(0, 0, 1, -179 * kPi / 180.0);
        const Quat m = Quat::nlerp(a, b, 0.5f);
        // El ángulo del resultado debe estar cerca de 180°, no de 0°.
        const float ang = 2.f * std::atan2(std::sqrt(m.x*m.x + m.y*m.y + m.z*m.z), m.w) * 180.f / kPi;
        check(ang > 170.f, "el nlerp entre 179° y −179° va por el camino corto");
    }

    // ── el orden de la orientación (como After Effects y EffectCraft) ──
    {
        // EffectCraft (MIT/Apache-2.0) define la orientación como
        // rotate_z * rotate_y * rotate_x: se aplica primero X, luego Y, luego
        // Z. Es el orden de After Effects. Se compara con esa definición.
        const Mat4 ref = mat4Mul(mat4Mul(mat4RotZ(0.3f), mat4RotY(0.2f)), mat4RotX(0.1f));
        const Mat4 mia = mat4FromQuat(quatFromEuler(0.1f, 0.2f, 0.3f));
        for (int c = 0; c < 4; ++c)
            for (int r = 0; r < 4; ++r)
                near(mia.at(c, r), ref.at(c, r), 1e-5, "el orden de la orientación es el de AE (X, luego Y, luego Z)");
    }

    // ── la cámara ─────────────────────────────────────────────────────
    {
        Camera3D cam;
        cam.x = 0; cam.y = 0; cam.z = -10;
        cam.fovY = 90;
        const Mat4 view = cam.view();
        const Mat4 proj = cam.projection(1.f);
        // Un punto en el origen de la composición, 10 unidades por delante.
        float vx = 0, vy = 0, vz = 0;
        mat4MulPoint(view, 0, 0, 0, vx, vy, vz);
        near(vz, 10, 1e-4, "la cámara mira desde −Z: el origen queda a +10 de profundidad");

        // El centro de la vista queda en el centro de la pantalla. La
        // proyección divide por w, que es la profundidad en el espacio de la
        // cámara (la fila 3 de la matriz es (0,0,1,0)).
        float px = 0, py = 0, pz = 0;
        mat4MulPoint(proj, vx, vy, vz, px, py, pz);
        const double w = vz;
        near(px / w, 0, 1e-4, "el centro de la vista queda en el centro (x)");
        near(py / w, 0, 1e-4, "el centro de la vista queda en el centro (y)");
        // La profundidad en el rango de Vulkan (0 cerca, 1 lejos).
        check(pz / w >= 0.f && pz / w <= 1.f, "la profundidad sale en el rango 0..1 de Vulkan");

        // Un punto a un lado se va a ese lado.
        mat4MulPoint(view, 1, 0, 0, vx, vy, vz);
        mat4MulPoint(proj, vx, vy, vz, px, py, pz);
        check(px / vz > 0.f, "un punto a la derecha cae a la derecha");
        check(py / vz == 0.f, "un punto a la derecha no sube ni baja");
    }

    // ── La capa 3D y la cámara (el modelo, ya con la matemática) ──────
    {
        // 1) La cámara mira al punto de interés.
        Camera3DData cam;
        cam.enabled = true;
        cam.posX.setKey(0, 0.f);
        cam.posY.setKey(0, 0.f);
        cam.posZ.setKey(0, -1000.f);
        cam.poiX.setKey(0, 0.f);
        cam.poiY.setKey(0, 0.f);
        cam.poiZ.setKey(0, 0.f);
        // El "adelante" de la cámara es su eje −Z llevados al mundo (solo la
        // rotación ✓).
        float fx, fy, fz;
        // Con la cámara en (0,0,−1000) y el punto de interés en el origen:
        // mira hacia +Z (hacia el origen ✓).
        cam.poiX.setKey(0, 0.f);
        cam.poiY.setKey(0, 0.f);
        cam.poiZ.setKey(0, 0.f);
        cam.posZ.setKey(0, -1000.f);
        const Camera3D c1 = cam.camera(0);
        mat4MulPoint(mat4FromQuat(c1.rot), 0.f, 0.f, -1.f, fx, fy, fz);
        near(fz, 1.f, 1e-3, "la cámara mira hacia su punto de interés");
        near(fx, 0.f, 1e-3, "y no se desvía de lado (X)");
        near(fy, 0.f, 1e-3, "ni de altura (Y)");

        // El punto de interés a la derecha: la cámara gira hacia él.
        cam.poiX.setKey(0, 1000.f);
        const Camera3D c2 = cam.camera(0);
        mat4MulPoint(mat4FromQuat(c2.rot), 0.f, 0.f, -1.f, fx, fy, fz);
        near(fx, 0.7071f, 1e-3, "con el punto de interés a la derecha, mira hacia él");
        near(fz, 0.7071f, 1e-3, "y en diagonal (está a la derecha y más lejos)");

        // El punto de interés EN la cámara: la orientación sale de los ejes.
        cam.poiX.setKey(0, 0.f);
        cam.poiY.setKey(0, 0.f);
        cam.poiZ.setKey(0, -1000.f);
        cam.rotY.setKey(0, 90.f);
        const Camera3D c3 = cam.camera(0);
        mat4MulPoint(mat4FromQuat(c3.rot), 0.f, 0.f, -1.f, fx, fy, fz);
        // La mano derecha: un giro de +90° sobre Y lleva el −Z al −X ✓.
        near(fx, -1.f, 1e-3, "sin punto de interés, manda la orientación de los ejes");
        cam.rotY.setKey(0, 0.f);

        // 2) La profundidad: una capa más lejos de la cámara está más
        //    "atrás" (más profundidad ✓). La cámara vuelve a mirar al
        //    origen (como al principio ✓).
        cam.poiZ.setKey(0, 0.f);
        cam.posZ.setKey(0, -1000.f);
        Layer3D near3d, far3d;
        near3d.is3D = true;
        far3d.is3D = true;
        near3d.posZ.setKey(0, 0.f);
        far3d.posZ.setKey(0, 500.f);
        const float dNear = layerDepth(near3d, 0, 0.f, 0.f, 960.f, 540.f, cam);
        const float dFar = layerDepth(far3d, 0, 0.f, 0.f, 960.f, 540.f, cam);
        check(dFar > dNear, "la capa más lejos tiene más profundidad");
        near(dNear, 1000.f, 1.0, "la profundidad es la distancia a la cámara");

        // 3) La matriz del modelo: la posición (2D en NDC → píxeles, y la
        //    profundidad) y la escala.
        Layer3D l;
        l.is3D = true;
        l.posZ.setKey(0, 250.f);
        const Mat4 m = layerModelMatrix(l, 0, 0.5f, 0.25f, 1.f, 1.f, 0.f, 0.f, 0.f, 960.f, 540.f);
        float mx, my, mz;
        mat4MulPoint(m, 0.f, 0.f, 0.f, mx, my, mz);
        near(mx, 480.f, 1e-3, "la posición X sale de las NDC a los píxeles");
        near(my, -135.f, 1e-3, "la Y del mundo va hacia arriba");
        near(mz, 250.f, 1e-3, "la profundidad es la Z del modelo");

        // 4) El giro sobre Z (el 3D + el 2D de la capa se suman ✓).
        Layer3D rz;
        rz.is3D = true;
        rz.rotZ.setKey(0, 90.f);
        const Mat4 mrot = layerModelMatrix(rz, 0, 0.f, 0.f, 1.f, 1.f, 0.f, 0.f, 0.f, 960.f, 540.f);
        mat4MulPoint(mrot, 100.f, 0.f, 0.f, mx, my, mz);
        near(mx, 0.f, 1e-2, "un giro de 90° lleva el eje X al eje Y");
        near(my, 100.f, 1e-2, "un giro de 90° lleva el eje X al eje Y (Y)");

        // 5) Una capa que no es 3D no tiene profundidad (0 ✓) y el modelo
        //    es el de siempre (la escala 1 = sin cambios ✓).
        Layer3D plain;
        const Mat4 mp = layerModelMatrix(plain, 0, 0.f, 0.f, 1.f, 1.f, 0.f, 0.f, 0.f, 960.f, 540.f);
        mat4MulPoint(mp, 10.f, 20.f, 0.f, mx, my, mz);
        near(mx, 10.f, 1e-3, "una capa normal no se mueve");
        near(my, 20.f, 1e-3, "una capa normal no se mueve (Y)");

        // 6) El pivote 3D (`anchorZ`): mover el ancla sin girar no desplaza la
        //    capa; al girar 90° sobre Y alrededor de anchorZ = 200, el centro
        //    (z = 0) orbita a x = -200, z = 200.
        Layer3D anc;
        anc.is3D = true;
        anc.anchorZ.setKey(0, 200.f);
        const Mat4 mAnc0 = layerModelMatrix(anc, 0, 0.f, 0.f, 1.f, 1.f, 0.f, 0.f, 0.f, 960.f, 540.f);
        mat4MulPoint(mAnc0, 0.f, 0.f, 0.f, mx, my, mz);
        near(mx, 0.f, 1e-3, "el pivote Z sin giro no desplaza X");
        near(mz, 0.f, 1e-3, "el pivote Z sin giro no desplaza Z");
        anc.rotY.setKey(0, 90.f);
        const Mat4 mAnc90 = layerModelMatrix(anc, 0, 0.f, 0.f, 1.f, 1.f, 0.f, 0.f, 0.f, 960.f, 540.f);
        mat4MulPoint(mAnc90, 0.f, 0.f, 0.f, mx, my, mz);
        near(mx, -200.f, 1e-2, "girar 90° en Y con anchorZ=200 orbita en X");
        near(mz, 200.f, 1e-2, "girar 90° en Y con anchorZ=200 lleva Z al pivote");

        // 7) La proyección perspectiva (homografía 3×3 para el compositor):
        //    en Z = 0 sin giro 3D coincide bit a bit con el transform 2D, y
        //    al alejar en Z o girar en Y proyecta en perspectiva real.
        Timeline tl;
        tl.addVideoTrack(TrackType::Main);
        auto c2d = std::make_unique<Clip>();
        c2d->id = 1;
        c2d->duration = 1'000'000;
        c2d->px.setKey(0, 0.2f);
        c2d->py.setKey(0, -0.15f);
        c2d->sx.setKey(0, 0.8f);
        c2d->sy.setKey(0, 1.2f);
        c2d->rot.setKey(0, 0.35f);
        c2d->ax.setKey(0, 0.1f);
        c2d->ay.setKey(0, -0.1f);
        Clip* clip = tl.videoTracks()[0]->insert(std::move(c2d));
        const float aspect = 540.f / 960.f;
        const Mat3 ref2d = worldTransform(tl, *clip, 0, aspect);
        clip->layer3d.is3D = true;
        const Mat3 proj0 = worldTransform(tl, *clip, 0, aspect);
        for (int i = 0; i < 9; ++i)
            near(proj0.m[i], ref2d.m[i], 1e-4, "en Z=0 sin giro 3D la proyección coincide con el 2D");

        // Al alejar la capa en Z, w_clip (m[8]) crece (> 1): se ve más pequeña.
        clip->px.setKey(0, 0.f); clip->py.setKey(0, 0.f);
        clip->sx.setKey(0, 1.f); clip->sy.setKey(0, 1.f);
        clip->rot.setKey(0, 0.f); clip->ax.setKey(0, 0.f); clip->ay.setKey(0, 0.f);
        clip->layer3d.posZ.setKey(0, 500.f);
        const Mat3 projFar = worldTransform(tl, *clip, 0, aspect);
        check(projFar.m[8] > 1.3f, "una capa alejada en +Z tiene w_clip > 1 (se encoge por perspectiva)");

        // Al girar 45° en Y, aparece escorzo perspectivo (m[2] != 0): un borde
        // se acerca y el otro se aleja.
        clip->layer3d.posZ.setKey(0, 0.f);
        clip->layer3d.rotY.setKey(0, 45.f);
        const Mat3 projTilt = worldTransform(tl, *clip, 0, aspect);
        check(std::fabs(projTilt.m[2]) > 0.1f, "el giro 3D en Y genera escorzo perspectivo (m[2] != 0)");
        check(projTilt.m[0] < 0.8f && projTilt.m[0] > 0.6f, "el ancho aparente se acorta con cos(45°)");

        // 8) Emparentado 3D: una capa hija hereda la profundidad y el giro 3D
        //    de su padre.
        auto childPtr = std::make_unique<Clip>();
        childPtr->id = 2;
        childPtr->start = 0;
        childPtr->duration = 1'000'000;
        childPtr->layer3d.is3D = true;
        childPtr->parentId = 1;
        tl.addVideoTrack(TrackType::Secondary);
        Clip* child = tl.videoTracks()[1]->insert(std::move(childPtr));
        clip->layer3d.rotY.setKey(0, 0.f);
        clip->layer3d.posZ.setKey(0, 600.f);
        const Mat3 childProj = worldTransform(tl, *child, 0, aspect);
        check(childProj.m[8] > 1.4f, "la hija 3D hereda el desplazamiento en Z del padre 3D");
        const float dChild = worldLayerDepth(tl, *child, 0, 960.f, 540.f);
        check(dChild > 1500.f, "worldLayerDepth incluye el desplazamiento en Z del padre 3D (600 + 1166)");

        // 9) Luz 3D (sombreado Lambertiano + especular Blinn-Phong):
        //    · De frente a la luz: máximo sombreado difuso y brillo especular.
        //    · Girada 80°: el término difuso cae hacia la luz ambiental y el especular desaparece.
        Light3DData light;
        light.enabled = true;
        light.posX.setKey(0, 0.f);
        light.posY.setKey(0, 0.f);
        light.posZ.setKey(0, -1000.f);
        light.intensity.setKey(0, 1.0f);
        light.ambient.setKey(0, 0.25f);
        light.specular.setKey(0, 0.40f);
        light.shininess.setKey(0, 24.0f);
        float shade0 = 0.f, spec0 = 0.f, shade80 = 0.f, spec80 = 0.f;
        const Mat4 mFlat = Mat4::identity();
        layer3DLighting(mFlat, tl.camera, light, 0, 540.f, shade0, spec0);
        near(shade0, 1.0f, 1e-3, "de frente a la luz: ambiente (0.25) + (1 - 0.25)*difusa (1.0) = 1.0");
        near(spec0, 0.40f, 1e-3, "de frente a la luz y cámara: reflejo especular máximo (0.40)");
        const Mat4 mGrazing = mat4RotY(float(80.0 * kPi / 180.0));
        layer3DLighting(mGrazing, tl.camera, light, 0, 540.f, shade80, spec80);
        check(shade80 < 0.45f && shade80 > 0.25f, "a 80° de inclinación el sombreado cae cerca del ambiente");
        check(spec80 < 0.01f, "a 80° de inclinación el brillo especular cae a casi cero");
    }

    // 10) Profundidad de campo (porte de EffectCraft): los coeficientes del
    //     plano de profundidad y del radio del desenfoque por capa.
    {
        Timeline tl;
        tl.addVideoTrack(TrackType::Main);
        auto cp = std::make_unique<Clip>();
        cp->id = 1;
        cp->duration = 1'000'000;
        cp->layer3d.is3D = true;
        Clip* clip = tl.videoTracks()[0]->insert(std::move(cp));
        const float aspect = 540.f / 960.f;
        LayerDofPass d;
        tl.camera.enabled = true;
        check(!layerDofPass(tl, *clip, 0, aspect, &d), "sin profundidad de campo activa no hay pase");
        tl.camera.dofEnabled = true;
        tl.camera.dofAperture.setKey(0, 25.f);
        tl.camera.dofBlur.setKey(0, 100.f);
        tl.camera.dofFocus.setKey(0, 1000.f);
        check(layerDofPass(tl, *clip, 0, aspect, &d), "capa 3D con profundidad de campo: hay pase");
        // La cámara por defecto está a 1000 px de la capa, de frente: la
        // profundidad es 1000 en toda la capa.
        near(d.a, 0.f, 1e-2, "de frente, z no cambia con u");
        near(d.b, 0.f, 1e-2, "de frente, z no cambia con v");
        near(d.c, 1000.f, 0.5, "de frente, z = distancia de la cámara (1000)");
        check(std::fabs(tl.camera.circleOfConfusion(1000.f, 0)) < 1e-6f, "en el plano de foco el CoC es 0");
        // Foco a 500: CoC = 25·|1000−500|/1000 = 12,5 px (diámetro, a 1080).
        tl.camera.dofFocus.setKey(0, 500.f);
        near(tl.camera.circleOfConfusion(1000.f, 0), 12.5f, 1e-3, "CoC de EffectCraft: apertura·|z−foco|/z·nivel");
        layerDofPass(tl, *clip, 0, aspect, &d);
        // u ∈ 0..1 ocupa 2·960·D/1000 px; el radio es la mitad del CoC.
        const float D = 540.f / std::tan(25.f * float(kPi) / 180.f);
        near(d.kU * 500.f, 6.25f / (2.f * 960.f * D / 1000.f), 1e-6, "radio en u = (CoC/2) / ancho en pantalla de la capa");
        near(d.kV * 500.f, 6.25f / (2.f * 540.f * D / 1000.f), 1e-6, "radio en v = (CoC/2) / alto en pantalla de la capa");
        // El nivel escala el desenfoque linealmente.
        tl.camera.dofBlur.setKey(0, 200.f);
        LayerDofPass d2;
        layerDofPass(tl, *clip, 0, aspect, &d2);
        near(d2.kU, 2.f * d.kU, 1e-9, "nivel 200 %: el doble de radio");
        // Inclinada 45° en Y: la profundidad cambia a lo ancho (desenfoque
        // progresivo) y no a lo alto.
        clip->layer3d.rotY.setKey(0, 45.f);
        layerDofPass(tl, *clip, 0, aspect, &d2);
        check(std::fabs(d2.a) > 500.f, "inclinada en Y: z varía con u");
        near(d2.b, 0.f, 1e-2, "inclinada en Y: z no varía con v");
        near(d2.c + 0.5f * d2.a, 1000.f, 0.5, "el centro de la capa sigue a 1000 px");
        // El iris: polígono de 3..10 lados, 0 = disco.
        tl.camera.irisSides = 6;
        layerDofPass(tl, *clip, 0, aspect, &d2);
        check(d2.irisSides == 6, "iris hexagonal");
        // Una capa 2D no se desenfoca.
        clip->layer3d.is3D = false;
        check(!layerDofPass(tl, *clip, 0, aspect, &d2), "una capa 2D no tiene profundidad de campo");
    }

    // ── El Z-BUFFER del 3D: la profundidad de una capa, píxel a píxel ──────
    //
    // La homografía que dibuja la capa lleva en su tercera fila el w_clip
    // (Z_cam/D). De ahí sale el 1/Z_cam de la capa, que es lo que va al
    // z-buffer: es AFÍN en la pantalla (para un plano), y eso es lo que
    // necesita el hardware, que interpola la profundidad linealmente.
    {
        const float fovY = 50.f;
        const float D = 540.f / std::tan(fovY * 0.5f * float(kPi) / 180.f);
        const float invD = 1.f / D;

        // Una capa de frente, sin giro: la profundidad es la misma en todas
        // las esquinas → el rango es un punto.
        Mat3 proj = Mat3::identity();
        LayerDepth3D r = layerDepth3DRange(proj, invD);
        check(r.usable, "capa de frente: el z-buffer sirve");
        near(r.uMin, invD, 1e-9, "capa de frente: 1/Z = 1/D");
        near(r.uMax, invD, 1e-9, "capa de frente: el rango es un punto");

        // Una capa inclinada 45° en Y: la profundidad varía a lo ancho. El
        // rango tiene que contener los cuatro valores de las esquinas.
        const float s = std::sin(45.f * float(kPi) / 180.f);
        // La columna 0 es el eje "u" del plano: con componente en Z, la
        // fila del w_clip varía con fx (la tercera fila es (m2, m5, m8)).
        proj = Mat3{{1.f, 0.f, s, 0.f, 1.f, 0.f, 0.f, 0.f, 1.f}};
        r = layerDepth3DRange(proj, invD);
        check(r.usable, "capa inclinada: el z-buffer sirve");
        check(r.uMin < r.uMax, "capa inclinada: el rango no es un punto");
        // w = m2·fx + m5·fy + m8 → con m2 = s: w ∈ [1−s, 1+s].
        near(r.uMin, invD / (1.f + s), 1e-6, "capa inclinada: 1/Z mínimo = el de la esquina más lejana");
        near(r.uMax, invD / (1.f - s), 1e-6, "capa inclinada: 1/Z máximo = el de la esquina más cerca");

        // Un plano que toca la cámara (w = 0 en una esquina) NO sirve: el
        // z-buffer se desactiva y la capa se dibuja como antes.
        proj = Mat3{{1.f, 0.f, 0.f, 0.f, 1.f, 0.f, 0.f, 0.f, 0.f}};
        r = layerDepth3DRange(proj, invD);
        check(!r.usable, "un plano que toca la cámara no entra en el z-buffer");

        // El mapeo: z crece con la distancia (el test de profundidad gana el
        // menor) y el bloque de más arriba recibe el tramo más cercano.
        const Depth3DMap m = depth3DMap(1.f / 1000.f, 1.f / 500.f, 0.f, 0.9f);
        const float zNear = m.alpha + m.beta * (1.f / 500.f);   // la capa más cerca
        const float zFar = m.alpha + m.beta * (1.f / 1000.f);  // la más lejos
        check(zNear < zFar, "en el z-buffer, la capa más cerca tiene la profundidad menor");
        check(zNear > 0.f && zFar < 1.f, "la profundidad del bloque queda dentro de [0,1]");
        // Con dos bloques, el de más arriba va SIEMPRE por delante: su
        // profundidad es menor que la del bloque de abajo, la suya.
        const Depth3DMap abajo = depth3DMap(1.f / 1000.f, 1.f / 500.f, 0.5f, 0.45f);
        const Depth3DMap arriba = depth3DMap(1.f / 1000.f, 1.f / 500.f, 0.f, 0.45f);
        check(arriba.alpha + arriba.beta * (1.f / 500.f) <
              abajo.alpha + abajo.beta * (1.f / 500.f),
              "el bloque de más arriba tiene la profundidad menor: no lo tapa el de abajo");
        check(abajo.alpha + abajo.beta * (1.f / 500.f) < 1.f, "el bloque de abajo no se sale del rango");
    }

    // ── Fase B1: LA CÁMARA COMO CAPA ───────────────────────────────────────
    //
    // La cámara activa sale de la capa de cámara que cubre el instante; si
    // no la hay, de la línea de tiempo (los proyectos anteriores dibujan
    // EXACTO igual ✓) y con enabled en falso, la implícita del 2D ✓.
    {
        const float aspect = 540.f / 960.f;
        const float halfW = 540.f / aspect, halfH = 540.f;
        Timeline tl;

        auto l3d = std::make_unique<Clip>();
        l3d->sourceId = 0;
        l3d->start = 0;
        l3d->duration = 8'000'000;
        l3d->layer3d.is3D = true;      // la capa queda en Z=0: sin cámara, w = 1 (el 2D exacto)
        tl.addVideoTrack(TrackType::Secondary);
        const Clip* capa3d = tl.videoTracks().back()->insert(std::move(l3d));

        // 1) Sin capas de cámara: la activa es la de la línea de tiempo; con
        //    la cámara implícita (enabled en falso), el 2D de siempre y la
        //    proyección coincide con la de siempre ✓.
        {
            const Camera3DData d;
            check(!d.enabled, "la cámara de fábrica está apagada (la implícita del 2D)");
            check(activeCamera3D(tl, 500'000, halfW, halfH).cam == &tl.camera,
                  "sin capas de cámara, la cámara activa es la de la línea de tiempo");
            const Mat3 sinCam = worldTransform(tl, *capa3d, 500'000, aspect);
            check(sinCam.m[8] == 1.f, "sin cámara la capa 3D con Z fijo se proyecta sin perspectiva (w = 1)");
        }

        // 2) Cámara legacy encendida: proyección de referencia.
        tl.camera.enabled = true;
        tl.camera.posX.setKey(0, -160.f);
        tl.camera.posX.setKey(8'000'000, 160.f);
        tl.camera.posY.setKey(0, 80.f);
        tl.camera.posZ.setKey(0, -1100.f);
        tl.camera.fov.setKey(0, 52.f);
        const Mat3 refLegacy = worldTransform(tl, *capa3d, 500'000, aspect);

        // 3) Una CAPA DE CÁMARA con los mismos datos: proyección IDÉNTICA
        //    (es la garantía del golden scene_3d_cam == scene_3d ✓).
        const TrackId camTrack = tl.addCameraTrack();
        auto cl = std::make_unique<Clip>();
        cl->sourceId = 0;
        cl->sourceType = SourceType::Video;
        cl->start = 0;
        cl->duration = 8'000'000;
        cl->cam = std::make_unique<Camera3DData>();
        Camera3DData& camDatos = *cl->cam;
        camDatos.enabled = true;
        camDatos.posX.setKey(0, -160.f);
        camDatos.posX.setKey(8'000'000, 160.f);
        camDatos.posY.setKey(0, 80.f);
        camDatos.posZ.setKey(0, -1100.f);
        camDatos.fov.setKey(0, 52.f);
        tl.addClip(camTrack, std::move(cl), false, /*overwrite=*/false);
        {
            const ActiveCamera3D ac = activeCamera3D(tl, 500'000, halfW, halfH);
            check(ac.cam == &camDatos, "con capa de cámara que cubre el instante, el dibujo sale de la capa");
            near(ac.cam->posX.evaluate(500'000), -140.f, 1e-3, "la posX de la capa está animada (−160 → 160)");
            const Mat3 refLayer = worldTransform(tl, *capa3d, 500'000, aspect);
            bool same = true;
            for (int i = 0; i < 9; ++i) same = same && refLayer.m[i] == refLegacy.m[i];
            check(same, "la capa de cámara con los mismos datos proyecta IDÉNTICO a la de la línea de tiempo");
        }

        // 4) Fuera del tramo de la capa: la línea de tiempo manda otra vez.
        //    (Se apaga la legacy: fuera del tramo, sin capa activa y sin
        //    cámara de línea, la proyección vuelve a la implícita del 2D ✓.)
        check(cameraLayerAt(tl, 500'000 + 9'000'000) == nullptr, "pasado su tramo, la capa de cámara no cubre");
        {
            tl.camera.enabled = false;
            const Mat3 fuera = worldTransform(tl, *capa3d, 9'500'000, aspect);
            check(fuera.m[8] == 1.f, "fuera del tramo de la capa y sin legacy, la proyección vuelve a la implícita");
            tl.camera.enabled = true;
        }

        // 5) La capa OCULTA no manda (queda la cámara de la línea de tiempo).
        Clip* camClip = tl.videoTracks()[camTrack]->clips_.front().get();
        camClip->hidden = true;
        check(activeCamera3D(tl, 500'000, halfW, halfH).cam == &tl.camera,
              "la capa de cámara oculta no es la activa (queda la de la línea de tiempo)");
        camClip->hidden = false;

        // 6) Editar: con capas de cámara, las órdenes de cámara editan la
        //    capa (la que cubre el cabezal; y aunque el cabezal esté fuera).
        {
            ClipId owner = 0;
            check(editingCameraData(tl, 500'000, &owner) == &camDatos && owner == camClip->id,
                  "las órdenes de cámara editan la capa de cámara que cubre el cabezal");
            owner = 0;
            check(editingCameraData(tl, 20'000'000, &owner) == &camDatos && owner == camClip->id,
                  "fuera del tramo, la edición sigue en la capa de cámara (como en AE)");
            owner = 0;
            check(editingCameraData(tl, 500'000, &owner) != &tl.camera || owner != 0,
                  "con capas de cámara, editar nunca va a la cámara de la línea de tiempo");
        }

        // 7) «Seguir a»: la cámara sigue la POSICIÓN del padre y NO salta al
        //    enlazar (la misma compensación parentInv de las capas ✓). La
        //    base del enlace y de la resolución: halfW = halfH = 540.
        {
            tl.camera.enabled = false;
            auto padreClip = std::make_unique<Clip>();
            padreClip->sourceId = 0;
            padreClip->start = 0;
            padreClip->duration = 4'000'000;
            padreClip->px.setKey(0, 0.f);
            padreClip->px.setKey(4'000'000, 0.25f);
            tl.addVideoTrack(TrackType::Freeform);
            const TrackId trk = TrackId(tl.videoTracks().size() - 1);
            // addClip reparte el id GLOBAL (los ids de pista se cruzan entre
            // pistas: dos pistas empiezan su contador en 1 ✓).
            const Clip* padre = tl.addClip(trk, std::move(padreClip), false, false);
            const ClipId padreId = padre->id;
            // El enlace (setParentClip): la inversa del mundo del padre en su
            // pose del medio (t = 2 s), guardada en parentInv.
            const TimeUs mid = padre->start + padre->duration / 2;
            const Mat3 inv = mat3Inverse(worldTransform(tl, *padre, mid, 1.f));
            camClip->parentId = padreId;
            const float pinv[6] = {inv.m[0], inv.m[1], inv.m[3], inv.m[4], inv.m[6], inv.m[7]};
            for (int i = 0; i < 6; ++i) camClip->parentInv[i] = pinv[i];
            {
                // La cámara de la prueba lleva la animación posX −160→160:
                // en el enlace (2 s) su local es −80 px. Con el padre en la
                // pose del enlace, el «seguir a» NO añade nada: −80.
                const ActiveCamera3D fc = activeCamera3D(tl, mid, halfH, halfH);
                near(fc.cam->posX.evaluate(mid), -80.f, 1e-2,
                     "«seguir a» no desplaza la cámara en la pose de referencia del enlace");
            }
            {
                // Al final del movimiento del padre (px = 0.25 NDC): la
                // cámara viaja CON él: su local (posX(4 s) = 0) más el delta
                // del padre desde el enlace (+0.125 NDC = 67.5 px).
                const ActiveCamera3D fc = activeCamera3D(tl, 4'000'000, halfH, halfH);
                near(fc.cam->posX.evaluate(4'000'000), 67.5f, 1e-2,
                     "la cámara sigue la posición de la capa padre");
            }
            {
                // Sin padre: vuelta a la posición local (0).
                camClip->parentId = 0;
                const ActiveCamera3D fc = activeCamera3D(tl, 4'000'000, halfH, halfH);
                near(fc.cam->posX.evaluate(4'000'000), 0.f, 1e-6,
                     "sin «seguir a», la cámara está en su posición local");
            }
        }
    }

    // ── La mezcla en el espacio de la cámara (B2) ─────────────────────────
    //
    // La afín que calcula cameraSpaceDepthCoeffs tiene que ser EXACTAMENTE el
    // 1/Z_cam del punto del plano que se ve en cada píxel: si no, el patrón se
    // mezcla en un sitio que no es el de la cámara y el efecto sale movido ✓.
    {
        const float halfW = 960.f, halfH = 540.f;
        Camera3DData cam;
        cam.enabled = true;
        cam.posX.setKey(0, 0.f);
        cam.posY.setKey(0, 0.f);
        cam.posZ.setKey(0, -1000.f);
        cam.poiX.setKey(0, 0.f);
        cam.poiY.setKey(0, 0.f);
        cam.poiZ.setKey(0, 0.f);

        const float fovY = 50.f;
        const float depthInvD = std::tan(fovY * 0.5f * 3.14159265358979f / 180.f) / halfH;
        // Un plano de frente y otro girado (la escena de la insignia ✓).
        for (int tilt = 0; tilt < 2; ++tilt) {
            Mat4 model = mat4Mul(mat4Translation(0.f, 0.f, 180.f),
                                 mat4Mul(mat4RotY(tilt ? 35.f : 0.f), mat4RotX(tilt ? 18.f : 0.f)));
            float h[9];
            projectModelMatrix3D(model, halfW, halfH, cam, 0, h);

            float coeff[3];
            cameraSpaceDepthCoeffs(h, depthInvD, halfW, halfH, coeff);

            // La afín tiene que coincidir con el 1/Z_cam exacto en varios
            // puntos de la pantalla ✓.
            const float puntos[5][2] = {{0.f, 0.f}, {0.6f, 0.f}, {-0.7f, 0.4f},
                                         {0.3f, -0.8f}, {-0.4f, -0.3f}};
            double worst = 0;
            for (const auto& pt : puntos) {
                const double exacto = exactInvZ(h, pt[0], pt[1], depthInvD);
                const double afin = coeff[0] + coeff[1] * pt[0] + coeff[2] * pt[1];
                worst = std::max(worst, std::fabs(exacto - afin));
            }
            check(worst < 1e-6, "la afín de 1/Z_cam coincide con la profundidad exacta");
            if (worst >= 1e-6) std::printf("       error máximo: %.8f\n", worst);

            // Un plano DE FRENTE tiene la profundidad constante: los
            // coeficientes de la pendiente son cero ✓ (y la mezcla en cámara
            // no cambia nada ✓).
            if (!tilt) {
                near(coeff[1], 0.0, 1e-9, "un plano de frente no tiene pendiente en X");
                near(coeff[2], 0.0, 1e-9, "un plano de frente no tiene pendiente en Y");
            } else {
                check(std::fabs(coeff[1]) > 1e-9 || std::fabs(coeff[2]) > 1e-9,
                      "un plano girado SÍ tiene pendiente (la perspectiva varía)");
            }
        }
    }

    std::printf("%s: %d comprobaciones, %d fallos\n", g_fail == 0 ? "OK" : "FALLOS", g_checks, g_fail);
    return g_fail == 0 ? 0 : 1;
}
