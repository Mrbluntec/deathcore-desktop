#pragma once
// NÚCLEO · La transformación afín 2D (la Mat3 de GLSL).
//
// Vive en su propio encabezado (y no en clip.h) porque la necesitan dos
// niveles: el clip (que compone su transform con el de la pista) y el modelo
// 3D (que devuelve la homografía del plano de la capa) ✓. Es el hermano
// 2D de transform3d.h (Mat4, cuaterniones y la cámara) ✓.
//
// Convención: COLUMN-MAJOR, como en GLSL — m[columna*3 + fila] ✓.
//   p' = A·p + t, con las columnas m[0..1] = col0, m[3..4] = col1 y
//   m[6..7] = la traslación ✓.

namespace dcore {

struct Mat3 { // affine 2D, column-major para GLSL
    float m[9];
    static Mat3 identity() { return {{1,0,0, 0,1,0, 0,0,1}}; }
};

inline Mat3 mat3Mul(const Mat3& x, const Mat3& y) {
    Mat3 r = Mat3::identity();
    r.m[0] = x.m[0] * y.m[0] + x.m[3] * y.m[1];
    r.m[1] = x.m[1] * y.m[0] + x.m[4] * y.m[1];
    r.m[3] = x.m[0] * y.m[3] + x.m[3] * y.m[4];
    r.m[4] = x.m[1] * y.m[3] + x.m[4] * y.m[4];
    r.m[6] = x.m[0] * y.m[6] + x.m[3] * y.m[7] + x.m[6];
    r.m[7] = x.m[1] * y.m[6] + x.m[4] * y.m[7] + x.m[7];
    return r;
}

// El producto 3×3 COMPLETO (la tercera fila es la profundidad w): lo
// necesitan las homografías del 3D ✓. Se lee igual que la Mat3 afín: la fila
// r de la matriz es (m[r], m[3+r], m[6+r]) ✓.
inline Mat3 mat3MulFull(const Mat3& x, const Mat3& y) {
    Mat3 r{};
    for (int c = 0; c < 3; ++c)
        for (int row = 0; row < 3; ++row)
            r.m[c*3+row] = x.m[0*3+row] * y.m[c*3+0]
                          + x.m[1*3+row] * y.m[c*3+1]
                          + x.m[2*3+row] * y.m[c*3+2];
    return r;
}

} // namespace dcore
