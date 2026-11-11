#version 450
// PARTÍCULAS · fragmento: disco suave que nace y muere.
//
// Sale PREMULTIPLICADO (rgb·a, a): la mezcla contra la base (la copia de la
// capa que hizo la CPU antes de dibujar) es over estándar con factores
// ONE / ONE_MINUS_SRC_ALPHA — el mismo convenio de todo el compositor.
layout(push_constant) uniform Push {
    vec4 meta;   // canvasW, canvasH, 0, 0
    vec4 tint;   // rgb, alpha global
} pc;

layout(location = 0) in vec2 vLocal;  // -1..1 dentro del quad
layout(location = 1) in vec4 vLook;   // age01, size, giro, seedF
layout(location = 0) out vec4 outColor;

void main() {
    // Disco suave: alpha del centro (1) al radio (0), con smoothstep.
    float d = clamp(1.0 - length(vLocal), 0.0, 1.0);
    float disc = d * d * (3.0 - 2.0 * d);
    // Vida: nace subiendo rápido (10 % de la vida), muere desvaneciéndose
    // con la edad al cuadrado (cae pronto, no al filo).
    float age = vLook.x;
    float fadeIn = smoothstep(0.0, 0.1, age);
    float fadeOut = (1.0 - age) * (1.0 - age);
    // Variación de brillo por partícula (seedF 0..1): 50..100 %.
    float a = disc * fadeIn * fadeOut * pc.tint.a * (0.5 + 0.5 * vLook.w);
    outColor = vec4(pc.tint.rgb * a, a);
}
