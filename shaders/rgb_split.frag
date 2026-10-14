#version 450
// Split de canales R/G/B en direcciones opuestas sobre un eje (angleDeg) —
// look de glitch/VHS o aberración cromática estilizada. amount en UV (0..1).
layout(set = 0, binding = 0) uniform sampler2D inputTex;
layout(push_constant) uniform Push {
    float amount;   // desplazamiento en UV, 0 = sin efecto
    float angleDeg; // dirección del split, 0 = horizontal
} pc;
layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 outColor;
void main() {
    float rad = radians(pc.angleDeg);
    vec2 dir = vec2(cos(rad), sin(rad)) * pc.amount;
    float r = texture(inputTex, vUv + dir).r;
    float g = texture(inputTex, vUv).g;
    float b = texture(inputTex, vUv - dir).b;
    float a = texture(inputTex, vUv).a;
    outColor = vec4(r, g, b, a);
}
