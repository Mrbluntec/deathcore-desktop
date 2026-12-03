#version 450
// Directional Blur (porte de EffectCraft blur :: directional_blur).
//
// Desenfoque lineal orientado en un ángulo específico para barridos rápidos,
// entradas con speed-ramp y transiciones de movimiento.
layout(set = 0, binding = 0) uniform sampler2D inputTex;
layout(push_constant) uniform Params {
    layout(offset = 0) float angleDeg;   // dirección en grados (-180..180)
    layout(offset = 4) float blurLength; // longitud normalizada del trazo ("length" en catalog.cpp)
    layout(offset = 8) float samples;    // número de muestras simétricas (3..32)
} pc;
layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 outColor;

void main() {
    if (pc.blurLength <= 1e-5) {
        outColor = texture(inputTex, vUv);
        return;
    }
    vec2 res = vec2(max(textureSize(inputTex, 0), ivec2(1)));
    vec2 aspectScale = vec2(min(res.x, res.y)) / res;
    vec2 pad = 0.5 / res;

    float rad = radians(pc.angleDeg);
    vec2 span = vec2(cos(rad), sin(rad)) * aspectScale * pc.blurLength;

    int n = clamp(int(round(pc.samples)), 3, 32);
    vec4 acc = vec4(0.0);
    for (int i = 0; i < 32; ++i) {
        if (i >= n) break;
        float u = (float(i) / float(n - 1)) - 0.5;
        vec2 uv = clamp(vUv + span * u, pad, vec2(1.0) - pad);
        acc += texture(inputTex, uv);
    }
    outColor = acc / float(n);
}
