#version 450
// ESCRITORIO · Profundidad de campo de una capa 3D (bokeh por recolección).
//
// Matemática de EffectCraft (crates/render/src/three_d/camera.rs, Dof::coc;
// © 2026 ArtCraft Team and the EffectCraft contributors, MIT OR Apache-2.0,
// ver licenses/EFFECTCRAFT_FILMCRAFT.md), llevada a un plano: la capa entra
// normalizada al lienzo (u, v = fit) y su profundidad de cámara es lineal en
// (u, v), así que cada texel sabe su propio radio de desenfoque (una capa
// inclinada se desenfoca de forma progresiva, como en After Effects):
//   z  = a·u + b·v + c          r = (kU, kV) · |z − foco|      (en u, v)
// Las muestras siguen la espiral del ángulo áureo (reparto uniforme en el
// disco, sin patrón visible). Con irisSides ≥ 3 el disco se deforma al
// polígono del diafragma (el bokeh hexagonal, girado irisRot).
// La capa llega con MARGEN (encogida 1/padScale alrededor del centro), para
// que el desenfoque pueda salirse de sus bordes como en After Effects; el
// dibujante agranda la transformación en la misma proporción.
// Entrada y salida en alfa premultiplicado.
layout(set = 0, binding = 0) uniform sampler2D inputTex;
layout(push_constant) uniform Params {
    float a, b, c;        // z(u, v), px del mundo
    float kU, kV;         // radio en u / v por px de desenfoque
    float focus;          // distancia de foco (px del mundo)
    float texW, texH;     // tamaño de la imagen en texels
    float maxR;           // tope del radio (en u, v)
    float irisRot;        // giro del diafragma (rad)
    int irisSides;        // 0 = disco · 3..10 = polígono
    float padScale;       // la capa ocupa 1/padScale de la imagen
} pc;
layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 outColor;

const float kGolden = 2.39996323;
const float kPi = 3.14159265;

void main() {
    vec2 uvL = (vUv - 0.5) * pc.padScale + 0.5;   // (u, v) de la capa
    float z = pc.a * uvL.x + pc.b * uvL.y + pc.c;
    float d = abs(z - pc.focus);
    vec2 r = min(vec2(pc.kU, pc.kV) * d, vec2(pc.maxR)) / pc.padScale;
    float rPx = max(r.x * pc.texW, r.y * pc.texH);
    if (z <= 0.0) {   // detrás de la cámara: el máximo
        r = vec2(pc.maxR) / pc.padScale;
        rPx = max(r.x * pc.texW, r.y * pc.texH);
    }
    if (rPx < 0.5) { outColor = texture(inputTex, vUv); return; }
    // Muestras ∝ área del disco, entre 8 y 160.
    int n = int(clamp(rPx * rPx * 0.75, 8.0, 160.0));
    float sides = float(pc.irisSides);
    float wedge = sides >= 3.0 ? 2.0 * kPi / sides : 0.0;
    vec4 sum = vec4(0.0);
    for (int i = 0; i < n; ++i) {
        float rho = sqrt((float(i) + 0.5) / float(n));
        float th = float(i) * kGolden;
        if (wedge > 0.0) {
            // Del disco al polígono inscrito-circunscrito: a lo largo del
            // ángulo, el borde del polígono está a cos(π/n)/cos(φ − π/n).
            float phi = mod(th - pc.irisRot, wedge);
            rho *= cos(wedge * 0.5) / cos(phi - wedge * 0.5);
        }
        vec2 off = vec2(cos(th), sin(th)) * rho * r;
        sum += texture(inputTex, vUv + off);
    }
    outColor = sum / float(n);
}
