#version 450
// Grano de película: ruido pseudo-aleatorio re-sembrado por uTime, así que
// no queda "pegado" a la imagen como un patrón estático. size escala el
// tamaño de grano (en texeles), luma-weighted para que se note más en
// sombras/medios tonos, como el grano de negativo real.
layout(set = 0, binding = 0) uniform sampler2D inputTex;
layout(push_constant) uniform Push {
    float intensity; // 0..1, fuerza del ruido
    float size;      // tamaño de grano en texeles (1 = por-pixel, >1 = más grueso)
    float uTime;     // segundos, anima el ruido entre frames
} pc;
layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 outColor;

float hash(vec2 p) {
    return fract(sin(dot(p, vec2(12.9898, 78.233))) * 43758.5453);
}

void main() {
    vec4 c = texture(inputTex, vUv);
    vec2 res = vec2(textureSize(inputTex, 0));
    vec2 grainUv = floor(vUv * res / max(pc.size, 1.0));
    float n = hash(grainUv + vec2(pc.uTime * 97.0, pc.uTime * 57.0)) - 0.5;
    float luma = dot(c.rgb, vec3(0.299, 0.587, 0.114));
    float weight = 1.0 - abs(luma - 0.5) * 1.2; // más grano en medios tonos
    vec3 grained = c.rgb + vec3(n) * pc.intensity * 0.35 * clamp(weight, 0.15, 1.0);
    outColor = vec4(clamp(grained, 0.0, 1.0), c.a);
}
