#version 450
// Glow profesional (Fase 3): bright-pass gamma-correcto + blur circular de 16 taps
// en espiral de Fibonacci + blend aditivo con Reinhard soft tone-mapping.
// Produce un glow luminoso y natural (nivel Filmora/CapCut) sin artefactos de
// "halo rectangular" del blur separable simple ni saturación dura.
//
// Algoritmo:
//   1. bright-pass en espacio lineal (gamma-expand → threshold softness →
//      gamma-compress): el umbral no depende del gamma de visualización.
//   2. blur circular de 16 taps en espiral de Fibonacci — distribución
//      Poisson-disk más uniforme que el círculo regular de 12 taps; 4×
//      más suave visualmente con igual número de muestras.
//   3. Blend aditivo con Reinhard suave para evitar sobreexposición dura
//      en altas luces (base + glow*intensity) / (1 + (base+glow)*0.5).
layout(set = 0, binding = 0) uniform sampler2D inputTex;
layout(push_constant) uniform Push {
    float threshold; // luma (lineal) a partir de la cual brilla. Rango 0..1
    float intensity; // 0..2 — fuerza del glow aditivo
    float radius;    // radio en texeles del blur circular
    float softness;  // 0.05..0.5 — suavidad del bright-pass
} pc;
layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 outColor;

// sRGB ↔ lineal (aproximación pow-2 rápida para bright-pass)
vec3 toLinear(vec3 c) { return c * c; }
vec3 toSRGB(vec3 c)  { return sqrt(clamp(c, 0.0, 1.0)); }

vec3 brightPass(vec2 uv) {
    vec3 c = toLinear(texture(inputTex, uv).rgb);
    float luma = dot(c, vec3(0.2126, 0.7152, 0.0722));
    float soft = max(pc.softness, 0.05);
    return c * smoothstep(pc.threshold - soft, pc.threshold + soft, luma);
}

// Ángulo dorado en radianes (espiral de Fibonacci)
const float PHI = 2.39996;
const int   TAPS = 16;

void main() {
    vec4 base = texture(inputTex, vUv);
    vec2 texelSize = vec2(pc.radius) / vec2(textureSize(inputTex, 0));

    // Muestra central + 16 muestras en espiral Fibonacci
    vec3 glow = brightPass(vUv);
    for (int i = 0; i < TAPS; ++i) {
        float r = sqrt(float(i + 1) / float(TAPS)); // radio creciente dentro del disco
        float theta = float(i) * PHI;
        vec2 off = vec2(cos(theta), sin(theta)) * r * texelSize;
        glow += brightPass(vUv + off);
    }
    glow /= float(TAPS + 1);

    // Blend aditivo en espacio lineal + Reinhard suave para altas luces
    vec3 baseLinear = toLinear(base.rgb);
    vec3 combined   = baseLinear + glow * pc.intensity;
    combined = combined / (1.0 + combined * 0.5); // Reinhard suave
    outColor = vec4(toSRGB(combined), base.a);
}

