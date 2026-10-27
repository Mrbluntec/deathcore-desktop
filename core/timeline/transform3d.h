#pragma once
// ─────────────────────────────────────────────────────────────────────────────
// Matemática 3D del compositor (Fase 3).
//
// Esto es el CIMIENTO del 3D, no el 3D entero: las matrices 4×4, los
// cuaterniones y las rotaciones por eje. El 3D de After Effects es un
// SISTEMA (cámara con perspectiva, capas con Z, orden por profundidad, luz y
// fusión 3D), y ese sistema es nuestro: la capa, el compositor y el modelo
// de datos. Aquí solo vive la matemática, que es estándar y se puede
// verificar con tests (como se hizo con los 32 modos de fusión: las fórmulas
// son conocidas, lo nuestro es escribirlas y comprobarlas).
//
// Convención: matrices 4×4 en COLUMNAS (como en GLSL: m[column*4 + fila]), con
// el Multiplicador por la IZQUIERDA (column-major: M·v), y el punto en el
// espacio homogéneo (x, y, z, w). La proyección de la cámara usa el eje Z de
// Vulkan (el eje Z apunta hacia el observador, el sistema de coordenadas es
// zurdo como en DirectX).
//
// No depende de la GPU ni de la plataforma: es del núcleo.
#include <cmath>

namespace dcore {

// Una matriz 4×4 en columnas (como en GLSL: m[columna*4 + fila]).
struct Mat4 {
    float m[16];

    static Mat4 identity() {
        return {{1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1}};
    }
    static Mat4 zero() { return {{0,0,0,0, 0,0,0,0, 0,0,0,0, 0,0,0,0}}; }

    float at(int col, int row) const { return m[col * 4 + row]; }
    float& at(int col, int row) { return m[col * 4 + row]; }
};

// M · v (el punto se transforma con la matriz a la IZQUIERDA).
inline void mat4MulPoint(const Mat4& a, float x, float y, float z, float& ox, float& oy, float& oz) {
    ox = a.at(0,0)*x + a.at(1,0)*y + a.at(2,0)*z + a.at(3,0);
    oy = a.at(0,1)*x + a.at(1,1)*y + a.at(2,1)*z + a.at(3,1);
    oz = a.at(0,2)*x + a.at(1,2)*y + a.at(2,2)*z + a.at(3,2);
}

// A · B (column-major: el resultado aplica primero B y luego A).
inline Mat4 mat4Mul(const Mat4& a, const Mat4& b) {
    Mat4 r = Mat4::zero();
    for (int c = 0; c < 4; ++c)
        for (int row = 0; row < 4; ++row) {
            float s = 0;
            for (int k = 0; k < 4; ++k) s += a.at(k, row) * b.at(c, k);
            r.at(c, row) = s;
        }
    return r;
}

inline Mat4 mat4Translation(float x, float y, float z) {
    Mat4 r = Mat4::identity();
    r.at(3, 0) = x; r.at(3, 1) = y; r.at(3, 2) = z;
    return r;
}

inline Mat4 mat4Scale(float x, float y, float z) {
    Mat4 r = Mat4::identity();
    r.at(0, 0) = x; r.at(1, 1) = y; r.at(2, 2) = z;
    return r;
}

// Giro alrededor de X (radianes), con la convención de la mano derecha.
inline Mat4 mat4RotX(float rad) {
    const float c = std::cos(rad), s = std::sin(rad);
    Mat4 r = Mat4::identity();
    r.at(1, 1) = c;  r.at(2, 1) = -s;
    r.at(1, 2) = s;  r.at(2, 2) = c;
    return r;
}

// Giro alrededor de Y.
inline Mat4 mat4RotY(float rad) {
    const float c = std::cos(rad), s = std::sin(rad);
    Mat4 r = Mat4::identity();
    r.at(0, 0) = c;  r.at(2, 0) = s;
    r.at(0, 2) = -s; r.at(2, 2) = c;
    return r;
}

// Giro alrededor de Z (el giro plano que ya usan los clips).
inline Mat4 mat4RotZ(float rad) {
    const float c = std::cos(rad), s = std::sin(rad);
    Mat4 r = Mat4::identity();
    r.at(0, 0) = c;  r.at(1, 0) = -s;
    r.at(0, 1) = s;  r.at(1, 1) = c;
    return r;
}

// ── Cuaterniones ───────────────────────────────────────────────────────────
// w + x·i + y·j + z·k. Se usan para interpolar rotaciones sin el "giro de
// Euler" (que da saltos al pasar de 179° a −179°).
struct Quat {
    float w = 1.f, x = 0.f, y = 0.f, z = 0.f;

    static Quat identity() { return {}; }
    static Quat fromAxisAngle(float ax, float ay, float az, float rad) {
        const float len = std::sqrt(ax*ax + ay*ay + az*az);
        if (len < 1e-8f) return {};
        const float s = std::sin(rad * 0.5f) / len;
        return {std::cos(rad * 0.5f), ax * s, ay * s, az * s};
    }
    float norm() const { return std::sqrt(w*w + x*x + y*y + z*z); }
    Quat normalized() const {
        const float n = norm();
        if (n < 1e-8f) return {};
        return {w/n, x/n, y/n, z/n};
    }
    // Hamilton: el producto a·b (primero b, luego a).
    Quat operator*(const Quat& o) const {
        return {w*o.w - x*o.x - y*o.y - z*o.z,
                w*o.x + x*o.w + y*o.z - z*o.y,
                w*o.y - x*o.z + y*o.w + z*o.x,
                w*o.z + x*o.y - y*o.x + z*o.w};
    }
    // Conjugado (el inverso de un cuaternión unitario).
    Quat conjugate() const { return {w, -x, -y, -z}; }
    // La interpolación lineal (nlerp) normalizada: barata y sin el
    // caso singular del slerp.
    static Quat nlerp(const Quat& a, const Quat& b, float t) {
        Quat r{b.w*(1-t) + a.w*t, b.x*(1-t) + a.x*t, b.y*(1-t) + a.y*t, b.z*(1-t) + a.z*t};
        // Si el camino pasa por el lado opuesto, se invierte para no dar la
        // vuelta larga.
        if (a.w*b.w + a.x*b.x + a.y*b.y + a.z*b.z < 0) {
            r.w = -r.w; r.x = -r.x; r.y = -r.y; r.z = -r.z;
        }
        return r.normalized();
    }
};

// El cuaternión de un giro por ejes. El ORDEN es el de After Effects (y el
// de EffectCraft, que lo toma de ahí): se aplica primero X, luego Y, luego Z
// (su `orientation` es rotate_z * rotate_y * rotate_x). Con el producto de
// Hamilton a·b (que aplica b primero), eso es qz * qy * qx.
inline Quat quatFromEuler(float rx, float ry, float rz) {
    const Quat qx = Quat::fromAxisAngle(1, 0, 0, rx);
    const Quat qy = Quat::fromAxisAngle(0, 1, 0, ry);
    const Quat qz = Quat::fromAxisAngle(0, 0, 1, rz);
    return (qz * qy * qx).normalized();
}

// La matriz de rotación de un cuaternión.
inline Mat4 mat4FromQuat(const Quat& q) {
    const Quat n = q.normalized();
    const float xx = n.x*n.x, yy = n.y*n.y, zz = n.z*n.z;
    const float xy = n.x*n.y, xz = n.x*n.z, yz = n.y*n.z;
    const float wx = n.w*n.x, wy = n.w*n.y, wz = n.w*n.z;
    Mat4 r = Mat4::identity();
    r.at(0,0) = 1 - 2*(yy + zz); r.at(1,0) = 2*(xy - wz);     r.at(2,0) = 2*(xz + wy);
    r.at(0,1) = 2*(xy + wz);     r.at(1,1) = 1 - 2*(xx + zz); r.at(2,1) = 2*(yz - wx);
    r.at(0,2) = 2*(xz - wy);     r.at(1,2) = 2*(yz + wx);     r.at(2,2) = 1 - 2*(xx + yy);
    return r;
}

// ── La cámara ──────────────────────────────────────────────────────────────
// Una cámara en perspectiva, con la convención de Vulkan (el eje Z apunta
// HACIA el observador, el espacio es zurdo). La proyección es la de Vulkan:
// el va de 0 (cerca) a 1 (lejos) y el punto se divide por z.
struct Camera3D {
    // La posición de la cámara (en el espacio de la composición).
    float x = 0.f, y = 0.f, z = -10.f;
    // La orientación (cuaternión).
    Quat rot = Quat::identity();
    // El campo de visión vertical, en grados.
    float fovY = 50.f;
    float zNear = 0.1f, zFar = 1000.f;

    // La matriz de vista (mundo → cámara).
    Mat4 view() const {
        // La inversa de la cámara: primero se deshace la rotación y luego
        // se translates.
        const Mat4 r = mat4FromQuat(rot);
        Mat4 t = Mat4::identity();
        t.at(3, 0) = -x; t.at(3, 1) = -y; t.at(3, 2) = -z;
        return mat4Mul(t, r);
    }
    // La matriz de proyección (cámara → clip), con el rango de profundidad de
    // Vulkan (0..1).
    //
    // `aspect` es el ASPECTO DEL CÓDIGO: alto/ancho (medioAlto/medioAncho) ✓,
    // NO ancho/alto. Con f = 1/tan(fovY/2):
    //   p00 = f·aspect → el medio ancho del lienzo queda en ±1 ✓
    //   p11 = −f       → la Y del mundo (que va hacia arriba) sale hacia
    //                    arriba en la pantalla: el NDC de Vulkan tiene la Y
    //                    hacia abajo (y = −1 es el borde superior ✓).
    Mat4 projection(float aspect) const {
        const float f = 1.f / std::tan(fovY * 0.5f * 3.14159265358979f / 180.f);
        Mat4 p = Mat4::zero();
        p.at(0, 0) = f * (aspect > 0.f ? aspect : 1.f);
        p.at(1, 1) = -f;
        // La profundidad sale 0 en el plano cercano y 1 en el lejano (Vulkan),
        // y w = z (la profundidad en el espacio de la cámara).
        //
        // OJO con el orden de los índices: at(COLUMNA, FILA). La matriz es
        //   [ f/a  0  0  0 ]  fila 0 = x_clip
        //   [ 0    f  0  0 ]  fila 1 = y_clip
        //   [ 0    0  A  B ]  fila 2 = z_clip
        //   [ 0    0  1  0 ]  fila 3 = w
        // así que A va en at(2,2), B en at(3,2) y el 1 de w en at(2,3).
        p.at(2, 2) = zFar / (zFar - zNear);
        p.at(3, 2) = -(zNear * zFar) / (zFar - zNear);
        p.at(2, 3) = 1.f;
        return p;
    }
};

} // namespace dcore
