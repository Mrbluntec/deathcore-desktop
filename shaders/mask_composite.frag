#version 450
// Fase C (grafo de composición, versión acotada): modula el alpha/color
// premultiplicado de una capa por la luminancia de OTRA capa (la "máscara"),
// sacada de un tercer clip cualquiera del proyecto. Es el caso de uso
// concreto que pidió el usuario ("mezclar capa A+B moduladas por una máscara
// de la capa C") implementado como un paso de post-proceso de 2 texturas —
// NO es un grafo de nodos genérico con orden topológico (eso exigiría
// reestructurar todo el Compositor/FrameRenderer para evaluar dependencias
// arbitrarias entre capas; ver ROADMAP.md, queda fuera de este pase).
layout(set = 0, binding = 0) uniform sampler2D inputTex; // la capa a modular (premultiplicada)
layout(set = 0, binding = 1) uniform sampler2D maskTex;  // frame RGBA8 de la capa-máscara
layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 outColor;
void main() {
    vec4 c = texture(inputTex, vUv);
    float m = dot(texture(maskTex, vUv).rgb, vec3(0.2126, 0.7152, 0.0722)); // luminancia Rec.709
    outColor = c * m; // escala color Y alpha por igual: sigue premultiplicado
}
