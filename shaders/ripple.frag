#version 450
// Ripple / Onda de Agua — Distorsión concéntrica animada
layout(set = 0, binding = 0) uniform sampler2D inputTex;
layout(push_constant) uniform Push {
    float amplitude; // Amplitud de onda (0.01 .. 0.06)
    float frequency; // Frecuencia de anillos (10.0 .. 40.0)
    float speed;     // Velocidad (1.0 .. 5.0)
    float uTime;     // Tiempo
} pc;
layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 outColor;

void main() {
    vec2 center = vec2(0.5, 0.5);
    vec2 toCenter = vUv - center;
    float dist = length(toCenter);
    
    vec2 dir = dist > 0.001 ? normalize(toCenter) : vec2(0.0);
    float wave = sin(dist * pc.frequency - pc.uTime * pc.speed * 4.0);
    
    // Atenuación suave hacia los bordes
    float falloff = clamp(1.0 - dist * 1.2, 0.0, 1.0);
    vec2 offset = dir * wave * pc.amplitude * falloff;
    
    vec2 warpedUv = clamp(vUv + offset, 0.0, 1.0);
    outColor = texture(inputTex, warpedUv);
}
