#version 450
// Mesh Warp — deforma la imagen como si estuviera sobre una malla elástica.
// La imagen se divide en una rejilla y cada celda se desplaza un poco (con
// ruido suave), como una tela que se abomba. Es el "wiggle" de After Effects
// pero en bloque: la deformación es continua, no por bloques.
layout(set = 0, binding = 0) uniform sampler2D inputTex;
layout(push_constant) uniform Push {
    float amplitude;   // cuánto se deforma (0..0.3)
    float frequency;   // celdas por lado (1..20)
    float speed;       // rapidez de la deformación (0..3)
    float uTime;       // tiempo
} pc;
layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 outColor;

float hash(vec2 p) {
    return fract(sin(dot(p, vec2(127.1, 311.7))) * 43758.5453);
}

float noise(vec2 p) {
    vec2 i = floor(p), f = fract(p);
    f = f * f * (3.0 - 2.0 * f);
    float a = hash(i), b = hash(i + vec2(1.0, 0.0));
    float c = hash(i + vec2(0.0, 1.0)), d = hash(i + vec2(1.0, 1.0));
    return mix(mix(a, b, f.x), mix(c, d, f.x), f.y);
}

void main() {
    vec2 uv = vUv;
    // El desplazamiento crece con la distancia al centro: el centro se queda
    // quieto y los bordes se mueven (como una lente).
    vec2 fromCenter = uv - 0.5;
    float r = length(fromCenter);
    // Dos noises independientes: uno por eje, desfasados.
    float t = pc.uTime * pc.speed;
    vec2 disp = vec2(
        noise(uv * pc.frequency + vec2(0.0, t)),
        noise(uv * pc.frequency + vec2(t, 37.0))
    ) - 0.5;
    // El centro se ancla: el desplazamiento es proporcional al radio.
    uv += disp * pc.amplitude * smoothstep(0.0, 0.5, r);
    outColor = texture(inputTex, clamp(uv, 0.0, 1.0));
}
