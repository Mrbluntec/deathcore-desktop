#version 450
// Heat Haze / Espejismo Térmico — Distorsión oscilante vertical por calor
layout(set = 0, binding = 0) uniform sampler2D inputTex;
layout(push_constant) uniform Push {
    float intensity; // Amplitud de distorsión (0.005 .. 0.04)
    float speed;     // Velocidad de oscilación (1.0 .. 4.0)
    float uTime;     // Tiempo
} pc;
layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 outColor;

void main() {
    float t = pc.uTime * pc.speed * 3.0;
    vec2 uv = vUv;
    
    // Combinación de 2 ondas armónicas desfasadas
    float waveX = sin(uv.y * 35.0 + t) * 0.6 + sin(uv.y * 70.0 - t * 1.5) * 0.4;
    float waveY = cos(uv.x * 25.0 + t * 0.8) * 0.3;
    
    // Más intenso en la mitad inferior
    float heightMask = smoothstep(0.0, 0.8, uv.y);
    vec2 offset = vec2(waveX, waveY) * pc.intensity * heightMask;
    
    vec2 warpedUv = clamp(uv + offset, 0.0, 1.0);
    outColor = texture(inputTex, warpedUv);
}
