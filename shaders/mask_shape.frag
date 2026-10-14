#version 450
// Máscara paramétrica (Fase: setClipMask paramétrico). Modula el alpha/color
// premultiplicado de la capa por una forma geométrica calculada por SDF, en
// vez del modelo "mask clip" (mask_composite.frag, que usa la luminancia de
// OTRO clip). type: 0=none 1=linear 2=mirror 3=radial 4=rectangle 5=heart
// 6=star — ordinales de MaskType (Kotlin). centerX/centerY en 0..1 (UV),
// scaleX/scaleY > 0, rotation en radianes, feather en 0..1 (ancho del borde
// suave en unidades normalizadas).
layout(set = 0, binding = 0) uniform sampler2D inputTex;
layout(push_constant) uniform Push {
    float type;
    float inverted;
    float feather;
    float centerX;
    float centerY;
    float scaleX;
    float scaleY;
    float rotation;
} pc;
layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 outColor;

// SDFs en espacio normalizado (forma de "radio" ~0.5 para caber en el frame).
float sdBox(vec2 p, vec2 b) {
    vec2 d = abs(p) - b;
    return length(max(d, 0.0)) + min(max(d.x, d.y), 0.0);
}

float sdHeart(vec2 p) {
    p.x = abs(p.x);
    if (p.y + p.x > 1.0)
        return sqrt(dot(p - vec2(0.25, 0.75), p - vec2(0.25, 0.75))) - 0.3535533905932738;
    return sqrt(min(dot(p - vec2(0.0, 1.0), p - vec2(0.0, 1.0)),
                    dot(p - 0.5 * max(p.x + p.y, 0.0), p - 0.5 * max(p.x + p.y, 0.0))))
           * sign(p.x - p.y);
}

// Estrella de 5 puntas (IQ), r = radio exterior, rf = radio interior relativo.
float sdStar5(vec2 p, float r, float rf) {
    const vec2 k1 = vec2(0.809016994375, -0.587785252292);
    const vec2 k2 = vec2(-k1.x, k1.y);
    p.x = abs(p.x);
    p -= 2.0 * max(dot(k1, p), 0.0) * k1;
    p -= 2.0 * max(dot(k2, p), 0.0) * k2;
    p.x = abs(p.x);
    p.y -= r;
    vec2 ba = rf * vec2(-k1.y, k1.x) - vec2(0.0, 1.0);
    float h = clamp(dot(p, ba) / dot(ba, ba), 0.0, r);
    return length(p - ba * h) * sign(p.y * ba.x - p.x * ba.y);
}

void main() {
    vec4 c = texture(inputTex, vUv);
    int t = int(pc.type + 0.5);
    if (t <= 0) { outColor = c; return; }

    // UV -> espacio de la forma: trasladar, rotar, escalar.
    vec2 p = vUv - vec2(pc.centerX, pc.centerY);
    float cr = cos(pc.rotation), sr = sin(pc.rotation);
    p = mat2(cr, -sr, sr, cr) * p;
    p.x /= max(pc.scaleX, 0.001);
    p.y /= max(pc.scaleY, 0.001);

    float d;
    if (t == 1)      d = p.x;                       // lineal: gradiente en x
    else if (t == 2) d = abs(p.x);                  // espejo: gradiente simétrico
    else if (t == 3) d = length(p) - 0.5;           // radial: círculo
    else if (t == 4) d = sdBox(p, vec2(0.5, 0.5));  // rectángulo
    else if (t == 5) d = sdHeart(p * 2.0) * 0.5;    // corazón
    else             d = sdStar5(p, 0.5, 0.5);      // estrella

    float f = clamp(pc.feather, 0.001, 0.5);
    float m = 1.0 - smoothstep(-f, f, d);
    if (pc.inverted > 0.5) m = 1.0 - m;

    outColor = vec4(c.rgb * m, c.a * m); // premultiplicado: escala color y alpha
}
