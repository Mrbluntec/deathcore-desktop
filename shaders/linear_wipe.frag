#version 450
// Linear Wipe (porte de EffectCraft transition :: linear_wipe).
//
// Recorte direccional con ángulo y calado suave animable de 0 a 1 (ideal para
// revelados de títulos, lower-thirds y capas). En completion == 0 es identidad
// exacta. Modula en espacio premultiplicado.
layout(set = 0, binding = 0) uniform sampler2D inputTex;
layout(push_constant) uniform Params {
    layout(offset = 0) float completion; // progreso del barrido (0..1)
    layout(offset = 4) float angleDeg;   // dirección del barrido en grados (-180..180)
    layout(offset = 8) float feather;    // suavizado del borde (0..0.5)
} pc;
layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 outColor;

void main() {
    vec4 src = texture(inputTex, vUv);
    float c = clamp(pc.completion, 0.0, 1.0);
    if (c <= 1e-4) {
        outColor = src;
        return;
    }
    if (c >= 0.9999) {
        outColor = vec4(0.0);
        return;
    }

    float rad = radians(pc.angleDeg);
    vec2 dir = vec2(cos(rad), sin(rad));
    float maxProj = 0.5 * (abs(dir.x) + abs(dir.y));
    float pos = 0.5 + dot(vUv - vec2(0.5), dir) / (2.0 * max(maxProj, 1e-5));

    float f = max(0.0005, pc.feather * 0.5);
    float thresh = mix(-f, 1.0 + f, c);
    float m = smoothstep(thresh - f, thresh + f, pos);
    outColor = vec4(src.rgb * m, src.a * m);
}
