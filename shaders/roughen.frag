#version 450
// Roughen — distorsión por ruido turbulento.
// Desplaza los píxeles usando ruido simplex-like (sin librería externa, usando
// seno叠加 con frecuencias crecientes) para crear textura irregular en bordes
// y superficies lisas. Equivalente simplificado al "Roughen" de After Effects.
layout(set = 0, binding = 0) uniform sampler2D inputTex;
layout(push_constant) uniform Push {
    float scale;        // densidad del ruido (10..200)
    float amplitude;    // magnitud del desplazamiento (0..0.3)
    float octaves;      // capas de detalle (1..6, entero)
} pc;
layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 outColor;

// Hash pseudoaleatorio determinístico basado en seno.
float hash(vec2 p) {
    return fract(sin(dot(p, vec2(127.1, 311.7))) * 43758.5453);
}

// Ruido 2D suave interpolar valores hash.
float noise(vec2 p) {
    vec2 i = floor(p);
    vec2 f = fract(p);
    f = f * f * (3.0 - 2.0 * f); // smoothing curve
    
    float a = hash(i);
    float b = hash(i + vec2(1.0, 0.0));
    float c = hash(i + vec2(0.0, 1.0));
    float d = hash(i + vec2(1.0, 1.0));
    
    return mix(mix(a, b, f.x), mix(c, d, f.x), f.y);
}

// Turbulencia: suma de ruidos a distintas frecuencias (Fractal Brownian Motion).
float fbm(vec2 p) {
    float value = 0.0;
    float amp = 0.5;
    float freq = pc.scale;
    
    for (int i = 0; i < 6; i++) {
        if (i >= int(pc.octaves)) break;
        value += amp * noise(p * freq);
        freq *= 2.0;
        amp *= 0.5;
        p += vec2(1.7, 9.2); // frecuencia offset para evitar aliasing visual
    }
    
    return value - 0.5; // centro en cero
}

void main() {
    // Generar desplazamiento bidimensional a partir del ruido.
    vec2 n = vec2(
        fbm(vUv * vec2(1.0, 0.0)),
        fbm(vUv * vec2(0.0, 1.0))
    ) * pc.amplitude;
    
    vec2 sampledUv = vUv + n;
    outColor = texture(inputTex, clamp(sampledUv, 0.0, 1.0));
}
