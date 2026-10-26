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

    std::printf("%s: %d comprobaciones, %d fallos\n", g_fail == 0 ? "OK" : "FALLOS", g_checks, g_fail);
    return g_fail == 0 ? 0 : 1;
}
