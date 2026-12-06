#version 450
// CC Light Burst 2.5 (After Effects CycoreFX): rayos volumétricos radiales
// emitidos desde zonas brillantes y bordes alfa desde (centerX, centerY).
layout(set = 0, binding = 0) uniform sampler2D inputTex;
layout(push_constant) uniform Params {
    layout(offset = 0)  float centerX;    // origen X (0..1)
    layout(offset = 4)  float centerY;    // origen Y (0..1)
    layout(offset = 8)  float rayLength;  // alcance del rayo (0.05..1.0)
    layout(offset = 12) float intensity;  // fuerza de los rayos (0..2.5)
} pc;
layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 outColor;

void main() {
    vec4 src = texture(inputTex, vUv);
    vec2 c = vec2(pc.centerX, pc.centerY);
    vec2 toC = c - vUv;

    const int STEPS = 20;
    float len = clamp(pc.rayLength, 0.01, 1.0) * 0.85;
    vec3 burst = vec3(0.0);
    float burstA = 0.0;
    float wSum = 0.0;

    for (int i = 0; i < STEPS; ++i) {
        float f = float(i) / float(STEPS);
        float w = (1.0 - f);
        vec2 uv = clamp(vUv + toC * (f * len), vec2(0.0), vec2(1.0));
        vec4 s = texture(inputTex, uv);
        float luma = dot(s.rgb, vec3(0.299, 0.587, 0.114));
        float m = smoothstep(0.15, 0.85, luma) * w;
        burst += s.rgb * m;
        burstA += s.a * m;
        wSum += w;
    }

    burst = (burst / max(wSum, 1e-4)) * max(0.0, pc.intensity);
    float aOut = clamp(max(src.a, (burstA / max(wSum, 1e-4)) * pc.intensity * 0.65), 0.0, 1.0);
    vec3 rgb = clamp(src.rgb + burst, vec3(0.0), vec3(4.0));
    outColor = vec4(rgb, aOut);
}
