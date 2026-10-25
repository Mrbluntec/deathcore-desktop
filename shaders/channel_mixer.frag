#version 450
// Channel Mixer — mezcla de canales de color.
// Redistribuye los valores R, G y B entre sí: cada canal de salida es una
// combinación lineal de los tres canales de entrada. Permite crear efectos
// en escala de gris, invertidos por canal, o combinaciones artísticas.
//
// Matriz 3×3 que se aplica así:
//   outR = rMixR * inR + rMixG * inG + rMixB * inB
//   outG = gMixR * inR + gMixG * inG + gMixB * inB
//   outB = bMixR * inR + bMixG * inG + bMixB * inB
layout(set = 0, binding = 0) uniform sampler2D inputTex;
layout(push_constant) uniform Push {
    // Fila roja (canal rojo de salida)
    float rMixR, rMixG, rMixB;
    // Fila verde (canal verde de salida)
    float gMixR, gMixG, gMixB;
    // Fila azul (canal azul de salida)
    float bMixR, bMixG, bMixB;
} pc;
layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 outColor;

void main() {
    vec4 src = texture(inputTex, vUv);
    
    outColor.r = clamp(
        src.r * pc.rMixR + src.g * pc.rMixG + src.b * pc.rMixB,
        0.0, 1.0
    );
    outColor.g = clamp(
        src.r * pc.gMixR + src.g * pc.gMixG + src.b * pc.gMixB,
        0.0, 1.0
    );
    outColor.b = clamp(
        src.r * pc.bMixR + src.g * pc.bMixG + src.b * pc.bMixB,
        0.0, 1.0
    );
    outColor.a = src.a;
}
