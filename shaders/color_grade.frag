#version 450
// Corrección de color: exposición, contraste, saturación, temperatura y
// tinte globales, más realce dirigido de luces y sombras. Contrato de push
// constants (std430, 7 escalares en este orden — ver ColorGradeEffect en
// catalog.cpp): exposure, contrast, saturation, temperature, tint,
// highlights, shadows. Con los valores de fábrica (0, 1, 1, 0, 0, 0, 0) el
// resultado es el píxel sin tocar.
//
// NOTA DE RECUPERACIÓN (2026-10-13): el fuente original de este shader se
// perdió por sobrescritura accidental durante una sesión de edición; esta
// implementación se reconstruyó a partir del contrato binario (el .spv de
// assets/shaders seguía vigente) y de la definición C++ del efecto. El
// invariante identidad-con-fábrica se conserva, pero los proyectos que
// usen «Corrección de color» con valores no neutros deben verificarse con
// golden.sh tras recompilar.
layout(set = 0, binding = 0) uniform sampler2D inputTex;
layout(push_constant) uniform Push {
    float exposure;     // paradas: 2^exposure
    float contrast;    // pivote en el gris medio (1 = neutro)
    float saturation;  // 1 = neutra
    float temperature; // − frío .. + cálido
    float tint;        // − verde .. + magenta
    float highlights;  // + aclara / − atenúa solo las luces
    float shadows;     // + aclara / − atenúa solo las sombras
} pc;
layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 outColor;

const vec3 kLuma = vec3(0.2126, 0.7152, 0.0722);   // BT.709

void main() {
    vec4 src = texture(inputTex, vUv);
    float a = max(src.a, 1e-5);
    vec3 c = clamp(src.rgb / a, 0.0, 1.0);          // sin premultiplicar

    c *= exp2(pc.exposure);                        // exposición en paradas
    c = (c - 0.5) * pc.contrast + 0.5;              // contraste con pivote en el gris
    // balance de blancos aproximado: temperatura mueve el eje azul-amarillo,
    // tinte el verde-magenta (escala comedida, como los offsets de las ruedas)
    c += vec3(pc.temperature * 0.10, pc.tint * 0.05, -pc.temperature * 0.10);
    float y = dot(c, kLuma);
    c = mix(vec3(y), c, pc.saturation);
    // realce por rango: el peso de cada píxel depende de su luminancia, así
    // las luces y las sombras se tocan sin arrastrarse a los medios
    c += pc.highlights * smoothstep(0.45, 0.95, y) * 0.25;
    c += pc.shadows * (1.0 - smoothstep(0.05, 0.55, y)) * 0.25;

    outColor = vec4(clamp(c, 0.0, 1.0) * src.a, src.a);
}