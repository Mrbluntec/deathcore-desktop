#version 450
layout(set = 0, binding = 0) uniform sampler2D inputTex;
layout(push_constant) uniform Push {
    float amplitude; // Amplitud (0.01..0.1)
    float frequency; // Frecuencia (5.0..40.0)
    float speed;     // Velocidad (0.5..5.0)
    float uTime;     // Tiempo
} pc;
layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 outColor;

void main() {
    float t = pc.uTime * pc.speed;
    vec2 uv = vUv;
    float waveX = sin(uv.y * pc.frequency + t) * pc.amplitude;
    float waveY = cos(uv.x * pc.frequency + t * 1.2) * pc.amplitude;
    vec2 warpedUv = clamp(uv + vec2(waveX, waveY), 0.0, 1.0);
    outColor = texture(inputTex, warpedUv);
}
