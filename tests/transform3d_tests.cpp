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
#include "core/timeline/clip.h"   // el clip 2D de referencia (el test del ácido ✓)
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
        //    OJO con la convención: la cámara mira hacia su +Z (la proyección
        //    divide por w = z, así que el "adelante" es el +Z ✓).
        Camera3DData cam;
        cam.enabled = true;
        cam.posX.setKey(0, 0.f);
        cam.posY.setKey(0, 0.f);
        cam.posZ.setKey(0, -1000.f);
        cam.poiX.setKey(0, 0.f);
        cam.poiY.setKey(0, 0.f);
        cam.poiZ.setKey(0, 0.f);
        // El "adelante" de la cámara es su eje +Z llevado al mundo (solo la
        // rotación ✓).
        float fx, fy, fz;
        // Con la cámara en (0,0,−1000) y el punto de interés en el origen:
        // mira hacia +Z (hacia el origen ✓).
        const Camera3D c1 = cam.camera(0);
        mat4MulPoint(mat4FromQuat(c1.rot), 0.f, 0.f, 1.f, fx, fy, fz);
        near(fz, 1.f, 1e-3, "la cámara mira hacia su punto de interés");
        near(fx, 0.f, 1e-3, "y no se desvía de lado (X)");
        near(fy, 0.f, 1e-3, "ni de altura (Y)");

        // El punto de interés a la derecha: la cámara gira hacia él.
        cam.poiX.setKey(0, 1000.f);
        const Camera3D c2 = cam.camera(0);
        mat4MulPoint(mat4FromQuat(c2.rot), 0.f, 0.f, 1.f, fx, fy, fz);
        near(fx, 0.7071f, 1e-3, "con el punto de interés a la derecha, mira hacia él");
        near(fz, 0.7071f, 1e-3, "y en diagonal (está a la derecha y más lejos)");

        // El punto de interés EN la cámara: la orientación sale de los ejes.
        cam.poiX.setKey(0, 0.f);
        cam.poiY.setKey(0, 0.f);
        cam.poiZ.setKey(0, -1000.f);
        cam.rotY.setKey(0, 90.f);
        const Camera3D c3 = cam.camera(0);
        mat4MulPoint(mat4FromQuat(c3.rot), 0.f, 0.f, 1.f, fx, fy, fz);
        // La mano derecha: un giro de +90° sobre Y lleva el +Z al +X ✓.
        near(fx, 1.f, 1e-3, "sin punto de interés, manda la orientación de los ejes");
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
        const Camera3D camNow = cam.camera(0);
        const Mat4 nearModel = layerModelMatrix(near3d, 0, 0.f, 0.f, 1.f, 1.f, 0.f, 0.f, 0.f, 960.f, 540.f);
        const Mat4 farModel = layerModelMatrix(far3d, 0, 0.f, 0.f, 1.f, 1.f, 0.f, 0.f, 0.f, 960.f, 540.f);
        const float dNear = layerDepth(nearModel, camNow);
        const float dFar = layerDepth(farModel, camNow);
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

        // 6) EL TEST DEL ÁCIDO: la 3D es una EXTENSIÓN del 2D. Una capa 3D
        //    en z=0, sin giro 3D y con la cámara de la composición, se ve
        //    EXACTAMENTE igual que la misma capa en 2D ✓. Si esto falla, la
        //    3D no es una extensión del 2D sino otra cosa.
        {
            const float halfW = 960.f, halfH = 540.f;
            const float k = halfH / halfW;   // el aspecto del código (alto/ancho ✓)

            Clip c;
            c.px.setKey(0, 0.25f);
            c.py.setKey(0, -0.5f);
            c.sx.setKey(0, 1.5f);
            c.sy.setKey(0, 1.5f);   // uniforme: el 2D gira en píxeles reales ✓
            c.rot.setKey(0, 0.4f);
            c.ax.setKey(0, 0.2f);
            c.ay.setKey(0, -0.1f);
            c.layer3d.is3D = true;

            const Mat3 m2d = c.buildTransform(0, k);

            Layer3D l3;
            l3.is3D = true;
            const Mat4 model = layerModelMatrix(l3, 0,
                                               c.px.evaluate(0), c.py.evaluate(0),
                                               c.sx.evaluate(0), c.sy.evaluate(0),
                                               c.rot.evaluate(0),
                                               c.ax.evaluate(0), c.ay.evaluate(0),
                                               halfW, halfH);
            const Mat3 h = layerHomography(model, compositionCamera(halfH), halfW, halfH);

            // Puntos del contenido, en píxeles del lienzo con la Y hacia
            // abajo (como en el 2D ✓).
            const float pts[4][2] = {{-400.f, -200.f}, {400.f, -200.f},
                                     {0.f, 300.f}, {123.f, -45.f}};
            for (const auto& p : pts) {
                // El 2D: el transform se aplica al NDC del contenido ✓.
                const float fx = p[0] / halfW, fy = p[1] / halfH;
                const float x2 = m2d.m[0] * fx + m2d.m[3] * fy + m2d.m[6];
                const float y2 = m2d.m[1] * fx + m2d.m[4] * fy + m2d.m[7];
                // El 3D: la homografía sobre el punto en píxeles del mundo
                // (con la Y hacia arriba ✓) y la división por la profundidad ✓.
                const float wx = p[0], wy = -p[1];
                const float w = h.m[2] * wx + h.m[5] * wy + h.m[8];
                const float x3 = (h.m[0] * wx + h.m[3] * wy + h.m[6]) / w;
                const float y3 = (h.m[1] * wx + h.m[4] * wy + h.m[7]) / w;
                near(x3, x2, 1e-3, "el test del ácido: el 3D coincide con el 2D (X)");
                near(y3, y2, 1e-3, "el test del ácido: el 3D coincide con el 2D (Y)");
            }
        }

        // 8) LA RUTA DEL COMPOSITOR: el 2D y el 3D tienen que dar la MISMA
        //    imagen. El shader hace el "contain" (la fuente encaja en el
        //    lienzo sin deformarse) y luego aplica el transform: en 2D al
        //    NDC del contenido, en 3D al PLANO de la capa (en píxeles del
        //    lienzo, con la Y hacia arriba ✓).
        //
        //    Esta es la convención que el shader usa de verdad (compositor.vert
        //    ✓): si cambia, este test lo dice.
        {
            const float W = 1280.f, H = 720.f;        // el lienzo
            const float srcW = 640.f, srcH = 480.f;   // la fuente (4:3: NO llena el lienzo ✓)
            const float halfW = W * 0.5f, halfH = H * 0.5f;
            const float k = halfH / halfW;

            Clip c;
            c.px.setKey(0, 0.25f);
            c.py.setKey(0, -0.5f);
            c.sx.setKey(0, 1.5f);
            c.sy.setKey(0, 1.5f);
            c.rot.setKey(0, 0.4f);
            c.ax.setKey(0, 0.2f);
            c.ay.setKey(0, -0.1f);
            c.layer3d.is3D = true;

            const Mat3 m2d = c.buildTransform(0, k);
            const Mat4 model = layerModelMatrix(c.layer3d, 0, c.px.evaluate(0), c.py.evaluate(0),
                                                c.sx.evaluate(0), c.sy.evaluate(0), c.rot.evaluate(0),
                                                c.ax.evaluate(0), c.ay.evaluate(0), halfW, halfH);
            const Mat3 h = layerHomography(model, compositionCamera(halfH), halfW, halfH);

            // El "contain" del shader: la fuente encaja en el lienzo ✓.
            const float sc = std::min(W / srcW, H / srcH);
            const float fx = sc * srcW / W, fy = sc * srcH / H;

            const float corners[4][2] = {{-1.f, -1.f}, {1.f, -1.f}, {-1.f, 1.f}, {1.f, 1.f}};
            for (const auto& cn : corners) {
                const float ndcX = cn[0] * fx, ndcY = cn[1] * fy;   // el fit del shader
                // El 2D: el transform se aplica al NDC del contenido ✓.
                const float x2 = m2d.m[0] * ndcX + m2d.m[3] * ndcY + m2d.m[6];
                const float y2 = m2d.m[1] * ndcX + m2d.m[4] * ndcY + m2d.m[7];
                // El 3D: el plano de la capa, en píxeles del lienzo ✓.
                const float lx = ndcX * halfW, ly = -ndcY * halfH;
                const float w3 = h.m[2] * lx + h.m[5] * ly + h.m[8];
                const float x3 = (h.m[0] * lx + h.m[3] * ly + h.m[6]) / w3;
                const float y3 = (h.m[1] * lx + h.m[4] * ly + h.m[7]) / w3;
                near(x3, x2, 1e-3, "la ruta del compositor: el 3D coincide con el 2D (X)");
                near(y3, y2, 1e-3, "la ruta del compositor: el 3D coincide con el 2D (Y)");
            }
        }

        // 7) La PERSPECTIVA: con la cámara de la composición, una capa más
        //    cerca de la cámara se ve MÁS GRANDE ✓.
        {
            const float halfW = 960.f, halfH = 540.f;
            Layer3D l3;
            l3.is3D = true;
            l3.posZ.setKey(0, 0.f);
            Layer3D closer = l3;
            closer.posZ.setKey(0, -400.f);   // más cerca de la cámara (posZ+ = más lejos ✓)
            const Camera3D camComp = compositionCamera(halfH);
            const Mat3 h0 = layerHomography(layerModelMatrix(l3, 0, 0.f, 0.f, 1.f, 1.f, 0.f, 0.f, 0.f, halfW, halfH),
                                            camComp, halfW, halfH);
            const Mat3 h1 = layerHomography(layerModelMatrix(closer, 0, 0.f, 0.f, 1.f, 1.f, 0.f, 0.f, 0.f, halfW, halfH),
                                            camComp, halfW, halfH);
            // El punto (400, 0) del contenido, en NDC.
            const float x0 = (h0.m[0] * 400.f + h0.m[6]) / (h0.m[2] * 400.f + h0.m[8]);
            const float x1 = (h1.m[0] * 400.f + h1.m[6]) / (h1.m[2] * 400.f + h1.m[8]);
            check(x1 > x0, "una capa más cerca de la cámara se ve más grande");
        }
    }

    std::printf("%s: %d comprobaciones, %d fallos\n", g_fail == 0 ? "OK" : "FALLOS", g_checks, g_fail);
    return g_fail == 0 ? 0 : 1;
}
