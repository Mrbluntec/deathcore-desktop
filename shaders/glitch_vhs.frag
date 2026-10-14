#version 450
// Glitch / VHS animado — portado de AuraPlay V1 Final
// (nova_core/src/engine/Shaders.hpp, EFFECT_GLITCH_SHADER, ~línea 452).
// Misma lógica que la referencia: RGB split que se desplaza con ruido
// temporal (uTime) + modulación de brillo tipo scanline (patrón senoidal).
// Traducido de GLSL ES 300 (OpenGL) a GLSL 450 con push-constants (Vulkan),
// mismo patrón que film_grain.frag (uTime via push-constant, no Property
// keyframeable — se deriva de TimeUs en fillParams cada frame).
layout(set = 0, binding = 0) uniform sampler2D inputTex;
layout(push_constant) uniform Push {
    float intensity;   // 0..1, fuerza global del glitch (split + scanlines)
    float scanlines;   // cantidad de líneas de scan visibles en pantalla
    float uTime;        // segundos, anima el ruido/RGB-split entre frames
} pc;
layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 outColor;

float rand(vec2 co) {
    return fract(sin(dot(co.xy, vec2(12.9898, 78.233))) * 43758.5453);
}

void main() {
    vec2 uv = vUv;
    float split = 0.02 * pc.intensity;

    // Ruido temporal: mismo cálculo que AuraPlay (rand(uv.y, uTime)),
    // desplaza la coordenada X antes de muestrear los 3 canales.
    float noise = rand(vec2(uv.y, pc.uTime)) * pc.intensity * 0.1;
    uv.x += noise;

    float r = texture(inputTex, vec2(uv.x + split, uv.y)).r;
    float g = texture(inputTex, uv).g;
    float b = texture(inputTex, vec2(uv.x - split, uv.y)).b;
    float a = texture(inputTex, uv).a;

    // Scanlines: patrón senoidal sobre Y, cantidad ajustable por parámetro
    // (AuraPlay usa una constante fija de 800; acá se expone como "scanlines").
    float scanline = sin(uv.y * pc.scanlines) * 0.04 * pc.intensity;

    outColor = vec4(clamp(r - scanline, 0.0, 1.0),
                     clamp(g - scanline, 0.0, 1.0),
                     clamp(b - scanline, 0.0, 1.0), a);
}
