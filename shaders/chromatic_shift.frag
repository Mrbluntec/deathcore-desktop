#version 450
// Chromatic Shift — Separación cromática RGB angular multi-direccional
layout(set = 0, binding = 0) uniform sampler2D inputTex;
layout(push_constant) uniform Push {
    float amount; // Cantidad de desplazamiento (0.0 .. 0.05)
    float angle;  // Ángulo en radianes (0.0 .. 6.28)
} pc;
layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 outColor;

void main() {
    vec2 dir = vec2(cos(pc.angle), sin(pc.angle)) * pc.amount;
    
    float r = texture(inputTex, clamp(vUv + dir, 0.0, 1.0)).r;
    float g = texture(inputTex, vUv).g;
    float b = texture(inputTex, clamp(vUv - dir, 0.0, 1.0)).b;
    float a = texture(inputTex, vUv).a;
    
    outColor = vec4(r, g, b, a);
}
