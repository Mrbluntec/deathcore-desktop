#version 450
// Drop Shadow (porte de EffectCraft perspective.rs :: drop_shadow).
//
// Proyecta una sombra paralela suave debajo del canal alfa de la capa, con
// distancia, ángulo, suavizado por disco Fibonacci y opción de solo sombra.
// Opera y devuelve color premultiplicado (Porter-Duff src over shadow).
layout(set = 0, binding = 0) uniform sampler2D inputTex;
layout(push_constant) uniform Params {
    layout(offset = 0)  float opacity;    // opacidad de la sombra (0..1)
    layout(offset = 4)  float angleDeg;   // dirección en grados (-180..180)
    layout(offset = 8)  float distance;   // desplazamiento normalizado (0..0.15)
    layout(offset = 12) float softness;   // radio de suavizado (0..0.08)
    layout(offset = 16) float shadowOnly; // >=0.5 devuelve solo la sombra
    layout(offset = 20) float colorR;     // rojo de la sombra (0..1)
    layout(offset = 24) float colorG;     // verde de la sombra (0..1)
    layout(offset = 28) float colorB;     // azul de la sombra (0..1)
} pc;
layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 outColor;

float sampleAlphaSafe(vec2 uv) {
    if (uv.x < 0.0 || uv.x > 1.0 || uv.y < 0.0 || uv.y > 1.0) return 0.0;
    return texture(inputTex, uv).a;
}

void main() {
    vec4 src = texture(inputTex, vUv);
    vec2 res = vec2(max(textureSize(inputTex, 0), ivec2(1)));
    vec2 aspectScale = vec2(min(res.x, res.y)) / res;

    float rad = radians(pc.angleDeg);
    vec2 off = vec2(cos(rad), sin(rad)) * aspectScale * pc.distance;
    vec2 baseUv = vUv - off;

    float blurA = sampleAlphaSafe(baseUv);
    float soft = max(0.0, pc.softness);
    if (soft > 1e-5) {
        const float PHI = 2.39996323;
        float wsum = 1.0;
        for (int i = 0; i < 12; ++i) {
            float r = sqrt(float(i + 1) / 12.0);
            float theta = float(i) * PHI;
            vec2 delta = vec2(cos(theta), sin(theta)) * r * soft * aspectScale;
            float w = exp(-r * r * 1.5);
            blurA += sampleAlphaSafe(baseUv + delta) * w;
            wsum += w;
        }
        blurA /= wsum;
    }

    float shA = clamp(blurA * clamp(pc.opacity, 0.0, 1.0), 0.0, 1.0);
    vec3 shPremul = vec3(pc.colorR, pc.colorG, pc.colorB) * shA;
    if (pc.shadowOnly >= 0.5) {
        outColor = vec4(shPremul, shA);
        return;
    }
    float outA = clamp(src.a + shA * (1.0 - src.a), 0.0, 1.0);
    vec3 outRgb = src.rgb + shPremul * (1.0 - src.a);
    outColor = vec4(outRgb, outA);
}
