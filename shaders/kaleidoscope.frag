#version 450
layout(set = 0, binding = 0) uniform sampler2D inputTex;
layout(push_constant) uniform Push {
    float segments; // Número de facetas (2.0..16.0)
    float speed;    // Velocidad de rotación
    float uTime;    // Tiempo en segundos
} pc;
layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 outColor;

void main() {
    vec2 uv = vUv - vec2(0.5);
    float radius = length(uv);
    float angle = atan(uv.y, uv.x);

    float segs = max(floor(pc.segments + 0.5), 2.0);
    float segmentAngle = 6.28318530718 / segs;

    float rot = pc.uTime * pc.speed;
    angle += rot;

    angle = mod(angle, segmentAngle);
    if (angle > segmentAngle * 0.5) {
        angle = segmentAngle - angle;
    }

    vec2 targetUv = vec2(cos(angle), sin(angle)) * radius + vec2(0.5);
    targetUv = fract(targetUv);

    outColor = texture(inputTex, targetUv);
}
