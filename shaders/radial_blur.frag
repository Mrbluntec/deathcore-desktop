#version 450
// Radial Fast Blur (estilo After Effects CC Radial Fast Blur): desenfoque
// radial de zoom y/o giro centrado en (centerX, centerY).
layout(set = 0, binding = 0) uniform sampler2D inputTex;
layout(push_constant) uniform Params {
    layout(offset = 0)  float centerX; // centro X (0..1)
    layout(offset = 4)  float centerY; // centro Y (0..1)
    layout(offset = 8)  float amount;  // intensidad de zoom radial (0..1.0)
    layout(offset = 12) float spin;    // ángulo de giro radial en grados (-45..45)
} pc;
layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 outColor;

void main() {
    float zoom = clamp(pc.amount, 0.0, 1.0) * 0.25;
    float spinRad = radians(clamp(pc.spin, -45.0, 45.0));
    if (zoom < 1e-4 && abs(spinRad) < 1e-4) {
        outColor = texture(inputTex, vUv);
        return;
    }
    vec2 center = vec2(pc.centerX, pc.centerY);
    vec2 rel = vUv - center;
    const int SAMPLES = 16;
    vec4 acc = vec4(0.0);
    float totalW = 0.0;
    for (int i = 0; i < SAMPLES; ++i) {
        float f = float(i) / float(SAMPLES - 1) - 0.5;
        float sc = 1.0 - zoom * (f + 0.5);
        float a = spinRad * f;
        float ca = cos(a), sa = sin(a);
        vec2 p = vec2(rel.x * ca - rel.y * sa, rel.x * sa + rel.y * ca) * sc + center;
        float w = 1.0 - abs(f) * 0.5;
        acc += texture(inputTex, clamp(p, vec2(0.0), vec2(1.0))) * w;
        totalW += w;
    }
    outColor = acc / max(totalW, 1e-4);
}
