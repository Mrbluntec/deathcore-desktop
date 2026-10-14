#version 450
// Curvas de tono vía LUT 1D horneada en CPU (ver CurvesEffect::rebakeLut()).
// A diferencia de evaluar el spline Catmull-Rom en el shader por-pixel (lo
// que exigiría pasar hasta 4 canales × 8 puntos × (x,y) = 256 bytes por
// push-constant, por encima del límite garantizado de 128), la curva
// completa — Master compuesta con R/G/B — se resuelve UNA vez en CPU cuando
// el usuario suelta el gesto, se hornea a una textura R8G8B8A8 de 256×1, y
// el shader solo hace 3 lecturas de textura por píxel. Barato en GPU,
// re-hornea solo al editar, no en cada frame.
layout(set = 0, binding = 0) uniform sampler2D inputTex;
layout(set = 0, binding = 1) uniform sampler2D lutTex; // 256x1: r=curvaR(x), g=curvaG(x), b=curvaB(x)
layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 outColor;
void main() {
    vec4 c = texture(inputTex, vUv);
    float r = texture(lutTex, vec2(c.r, 0.5)).r;
    float g = texture(lutTex, vec2(c.g, 0.5)).g;
    float b = texture(lutTex, vec2(c.b, 0.5)).b;
    outColor = vec4(r, g, b, c.a);
}
