#version 450
// Esquinas redondas: recorta la capa con un rectángulo de esquinas curvas
// (distancia con signo de un rectángulo redondeado). Sirve para cualquier
// capa; en los elementos de shader convierte el cuadro en una tarjeta.
//   radius  : radio de las esquinas como fracción del lado MENOR (0 = vivas,
//             0.5 = cápsula / círculo).
//   feather : suavizado del borde, también como fracción del lado menor.
// La capa está premultiplicada: se escala el pixel entero. El suavizado cae
// por DENTRO del cuadro, así el borde nunca se come el exterior de la imagen.
layout(set = 0, binding = 0) uniform sampler2D inputTex;
layout(push_constant) uniform Push {
    float radius;
    float feather;
} pc;
layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 outColor;
void main() {
    vec4 c = texture(inputTex, vUv);
    if (pc.radius <= 0.0) { outColor = c; return; }     // esquinas vivas: la capa tal cual
    vec2 size = vec2(textureSize(inputTex, 0));
    float side = min(size.x, size.y);
    float r = clamp(pc.radius, 0.0, 0.5) * side;
    vec2 half_ = size * 0.5;
    vec2 q = abs((vUv - 0.5) * size) - (half_ - vec2(r));
    float d = length(max(q, vec2(0.0))) + min(max(q.x, q.y), 0.0) - r;   // < 0 dentro
    float f = max(pc.feather * side, 1.0);                               // al menos 1 px
    outColor = c * (1.0 - smoothstep(-f, 0.0, d));
}
