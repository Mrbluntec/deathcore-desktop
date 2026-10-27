#version 450
// Channel Grain (After Effects Noise & Grain › Add Grain) — grano fotoquímico
// avanzado con intensidad independiente por canal (R, G, B), tamaño de grano
// con interpolación bilineal suave, saturación del grano y curva de respuesta
// en sombras/luces.
layout(set = 0, binding = 0) uniform sampler2D inputTex;
layout(push_constant) uniform Params {
    layout(offset = 0)  float amountR;         // intensidad canal rojo (0..1)
    layout(offset = 4)  float amountG;         // intensidad canal verde (0..1)
    layout(offset = 8)  float amountB;         // intensidad canal azul (0..1)
    layout(offset = 12) float size;            // tamaño del grano en píxeles (1..8)
    layout(offset = 16) float saturation;      // 0 = monocromo, 1 = grano RGB puro por emulsión
    layout(offset = 20) float shadowWeight;    // respuesta en sombras/medios (0..1)
    layout(offset = 24) float highlightWeight; // respuesta en altas luces (0..1)
    layout(offset = 28) float uTime;           // tiempo en segundos (semilla animada)
} pc;
layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 outColor;

vec3 hash3(vec2 p) {
    vec3 p3 = fract(vec3(p.xyx) * vec3(0.1031, 0.1030, 0.0973));
    p3 += dot(p3, p3.yxz + 33.33);
    return fract((p3.xxy + p3.yzz) * p3.zyx) - 0.5;
}

// Ruido suave por canal con interpolación bilineal entre celdas de tamaño `size`.
vec3 smoothGrain(vec2 uv, vec2 res, float grainSize, float seed) {
    vec2 p = uv * res / max(grainSize, 1.0) + vec2(seed * 73.1, seed * 41.7);
    vec2 i = floor(p);
    vec2 f = fract(p);
    vec2 u = f * f * (3.0 - 2.0 * f);
    vec3 a = hash3(i);
    vec3 b = hash3(i + vec2(1.0, 0.0));
    vec3 c = hash3(i + vec2(0.0, 1.0));
    vec3 d = hash3(i + vec2(1.0, 1.0));
    return mix(mix(a, b, u.x), mix(c, d, u.x), u.y);
}

void main() {
    vec4 c = texture(inputTex, vUv);
    vec2 res = vec2(max(textureSize(inputTex, 0), ivec2(1)));
    // Cuantizamos uTime a 24 pasos por segundo como cadencia de película
    float frameSeed = floor(pc.uTime * 24.0 + 0.5);
    vec3 nRgb = smoothGrain(vUv, res, max(1.0, pc.size), frameSeed);
    float nMono = dot(nRgb, vec3(0.299, 0.587, 0.114));
    vec3 n = mix(vec3(nMono), nRgb, clamp(pc.saturation, 0.0, 1.0));

    float luma = dot(c.rgb, vec3(0.299, 0.587, 0.114));
    float resp = mix(clamp(pc.shadowWeight, 0.0, 1.0),
                     clamp(pc.highlightWeight, 0.0, 1.0),
                     smoothstep(0.15, 0.85, luma));

    vec3 amp = vec3(max(0.0, pc.amountR), max(0.0, pc.amountG), max(0.0, pc.amountB));
    vec3 grained = c.rgb + n * amp * resp * 0.45;
    outColor = vec4(clamp(grained, 0.0, 1.0), c.a);
}
