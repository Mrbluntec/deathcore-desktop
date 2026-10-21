#version 450
// ESCRITORIO · Pasado de display: convierte el lienzo de trabajo al espacio de
// la pantalla.
//
// El lienzo de trabajo guarda los valores ENCABEZADOS de la fuente (su curva
// de transferencia). Para una fuente sRGB/BT.709 eso ya es lo que se
// muestra. Para una fuente HDR (PQ = ST 2084, o HLG = BT.2100) NO: mostrar
// valores PQ como si fueran sRGB deja la imagen lavada (es lo que pasaba: un
// PQ se veía blanquecino).
//
// Aquí se deshace la curva (encoded → lineal), se aplica un mapeo de tonos
// (Reinhard extendido, con punto blanco configurable) y se vuelve a codificar
// a sRGB para la pantalla.
//
// OJO: el espacio de trabajo es de 8 bits, así que esto NO es HDR de verdad:
// los valores por encima de 1.0 ya están recortados en el lienzo. Lo que
// arregla es el COLOR: la imagen se ve como la fuente, no lavada. El HDR
// con margen real (espacio de trabajo flotante) es la fase 4 del plan.
//
// El color viene PREMULTIPLICADO (como el resto del compositor): se
// transforma el color y el alfa se conserva.
layout(set = 0, binding = 0) uniform sampler2D inputTex;
layout(push_constant) uniform Params {
    layout(offset = 0) float transfer;   // 0 = sRGB/BT.709 · 1 = PQ (ST 2084) · 2 = HLG (BT.2100)
    layout(offset = 4) float whitePoint;  // del mapeo de tonos (1 = recorte puro)
    layout(offset = 8) float exposure;    // stops de exposición (2^exposure)
} pc;
layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 outColor;

// ── PQ (SMPTE ST 2084): señal → lineal ────────────────────────────────────
// La EOTF de ST 2084 es
//   X = E'^(1/m2) = (c1 + c2·Y^m1) / (1 + c3·Y^m1)
// y despejando Y^m1 queda
//   Y^m1 = (X − c1) / (c2 − c3·X)
// OJO: la versión simplificada (sin el término c3·X) devuelve ~0 para
// cualquier valor y deja la imagen en negro; y con las constantes "grandes"
// (c2=75,4) tampoco. Con c2=18,8515625 y c3=18,6875, PQ 0,58 da 201,7
// nits (el blanco de referencia son 203).
float pqToLinear(float e) {
    const float m1 = 2610.0 / 16384.0;   // 0.1593017578125
    const float m2 = 2523.0 / 32.0;         // 78.84375
    const float c1 = 3424.0 / 4096.0;      // 0.8359375
    const float c2 = 2413.0 / 128.0;       // 18.8515625
    const float c3 = 2392.0 / 128.0;       // 18.6875
    e = clamp(e, 0.0, 1.0);
    const float x = pow(e, 1.0 / m2);
    const float num = max(x - c1, 0.0);
    const float den = max(c2 - c3 * x, 1e-6);
    const float y = pow(num / den, 1.0 / m1);   // L / 10000
    // La señal 1.0 = 10000 nits; el blanco de referencia (BT.2408) = 203 nits.
    return y * 10000.0 / 203.0;
}

// ── HLG (BT.2100): señal → lineal (OETF inversa) ───────────────────────
float hlgToLinear(float e) {
    const float a = 0.17883277;
    const float b = 0.28466892;
    const float c = 0.55991073;
    e = clamp(e, 0.0, 1.0);
    if (e <= 1.0 / 12.0) return e * e / 3.0;
    return (exp((e - c) / a) + b) / 12.0;
}

// ── sRGB: lineal → señal ─────────────────────────────────────────────────
float linearToSrgb(float c) {
    c = max(c, 0.0);
    return (c <= 0.0031308) ? (12.92 * c) : (1.055 * pow(c, 1.0 / 2.4) - 0.055);
}

// Mapeo de tonos de Reinhard extendido: las altas luces caen en lugar de
// recortarse de golpe.
vec3 toneMap(vec3 c, float w) {
    return c * (1.0 + c / max(w * w, 1e-4)) / (1.0 + c);
}

void main() {
    vec4 src = texture(inputTex, vUv);
    int tr = int(pc.transfer + 0.5);
    // Sin transformación (sRGB/BT.709): el lienzo ya está en el espacio de
    // la pantalla y no se toca NADA. Es lo que garantiza que el paso no altere
    // los proyectos normales.
    if (tr == 0) { outColor = src; return; }

    float a = src.a;
    vec3 rgb = a > 1e-5 ? src.rgb / a : vec3(0.0);   // color recto
    if (tr == 1) {
        rgb = vec3(pqToLinear(rgb.r), pqToLinear(rgb.g), pqToLinear(rgb.b));
    } else {
        rgb = vec3(hlgToLinear(rgb.r), hlgToLinear(rgb.g), hlgToLinear(rgb.b));
        // El blanco de referencia de HLG (0,75 de señal) es 203 nits: se
        // escala para que 1,0 sea el blanco de la pantalla.
        rgb *= 3.7727;
    }
    rgb *= exp2(pc.exposure);
    rgb = toneMap(rgb, max(pc.whitePoint, 1.0));
    vec3 disp = vec3(linearToSrgb(rgb.r), linearToSrgb(rgb.g), linearToSrgb(rgb.b));
    // Se vuelve a premultiplicar (el compositor trabaja premultiplicado).
    outColor = vec4(disp * a, a);
}
