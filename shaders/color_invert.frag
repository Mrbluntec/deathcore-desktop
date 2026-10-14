#version 450
layout(set = 0, binding = 0) uniform sampler2D inputTex;
layout(push_constant) uniform Push {
    float intensity; // 0.0 = original, 1.0 = invertido
    float solarize;  // Umbral de solarización
} pc;
layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 outColor;

void main() {
    vec4 col = texture(inputTex, vUv);
    vec3 inverted = vec3(1.0) - col.rgb;

    if (pc.solarize > 0.01) {
        float thresh = pc.solarize;
        inverted.r = (col.r < thresh) ? (1.0 - col.r) : col.r;
        inverted.g = (col.g < thresh) ? (1.0 - col.g) : col.g;
        inverted.b = (col.b < thresh) ? (1.0 - col.b) : col.b;
    }

    vec3 result = mix(col.rgb, inverted, clamp(pc.intensity, 0.0, 1.0));
    outColor = vec4(result, col.a);
}
