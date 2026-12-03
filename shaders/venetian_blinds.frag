#version 450
// Venetian Blinds (porte de EffectCraft transition :: venetian_blinds).
//
// Revelado o cierre en lamas paralelas con ángulo, ancho y calado animables.
// En completion == 0 es identidad exacta. Modula en espacio premultiplicado.
layout(set = 0, binding = 0) uniform sampler2D inputTex;
layout(push_constant) uniform Params {
    layout(offset = 0)  float completion; // progreso del cierre de lamas (0..1)
    layout(offset = 4)  float angleDeg;   // ángulo de las lamas (-180..180)
    layout(offset = 8)  float width;      // ancho normalizado de cada lama (0.01..0.5)
    layout(offset = 12) float feather;    // suavizado del borde (0..0.5)
} pc;
layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 outColor;

void main() {
    vec4 src = texture(inputTex, vUv);
    float comp = clamp(pc.completion, 0.0, 1.0);
    if (comp <= 1e-4) {
        outColor = src;
        return;
    }
    if (comp >= 0.9999) {
        outColor = vec4(0.0);
        return;
    }

    vec2 res = vec2(max(textureSize(inputTex, 0), ivec2(1)));
    float minDim = min(res.x, res.y);
    vec2 p = (vUv - vec2(0.5)) * (res / minDim);

    float rad = radians(pc.angleDeg);
    float cs = cos(rad), sn = sin(rad);
    float coord = p.x * cs + p.y * sn;

    float cell = fract(coord / max(0.01, pc.width) + 0.5);
    float d = abs(cell - 0.5) * 2.0;

    float f = max(0.0005, pc.feather);
    float thresh = mix(-f, 1.0 + f, comp);
    float m = smoothstep(thresh - f, thresh + f, d);
    outColor = vec4(src.rgb * m, src.a * m);
}
