#version 450
// PARTÍCULAS · fragmento: 7 formas de sprite (porte de EffectCraft sprites.rs)
// y herencia de color desde el punto de nacimiento en la capa.
//
// Sale PREMULTIPLICADO (rgb·a, a): la mezcla contra la base (la copia de la
// capa que hizo la GPU antes de dibujar) es over estándar con factores
// ONE / ONE_MINUS_SRC_ALPHA — el mismo convenio de todo el compositor.
layout(set = 0, binding = 1) uniform sampler2D layerTex;

layout(push_constant) uniform Push {
    vec4 meta;   // canvasW, canvasH, shape (0..6), inheritColor (0..1)
    vec4 tint;   // rgb, alpha global
} pc;

layout(location = 0) in vec2 vLocal;   // -1..1 dentro del quad
layout(location = 1) in vec4 vLook;    // age01, size, giro, seedF
layout(location = 2) in vec2 vBirthUv; // UV del nacimiento en layerTex
layout(location = 0) out vec4 outColor;

void main() {
    int shape = int(floor(pc.meta.z + 0.5));
    float inheritColor = clamp(pc.meta.w, 0.0, 1.0);

    float cov = 0.0;
    float shadeMul = 1.0;
    float specAdd = 0.0;

    if (shape <= 0) {
        // 0: Disco suave (alpha del centro 1 al radio 0, con smoothstep — golden original).
        float d = clamp(1.0 - length(vLocal), 0.0, 1.0);
        cov = d * d * (3.0 - 2.0 * d);
    } else if (shape == 1) {
        // 1: Disco nítido anti-aliased.
        float rPx = max(vLook.y * 0.5, 0.5);
        cov = clamp((1.0 - length(vLocal)) * rPx + 0.5, 0.0, 1.0);
    } else if (shape == 2) {
        // 2: Esfera iluminada (luz superior-izquierda + brillo especular Phong).
        float rPx = max(vLook.y * 0.5, 0.5);
        cov = clamp((1.0 - length(vLocal)) * rPx + 0.5, 0.0, 1.0);
        vec2 nxy = vLocal;
        float nz = sqrt(max(0.0, 1.0 - dot(nxy, nxy)));
        vec3 L = normalize(vec3(-0.48, -0.58, 0.66));
        float diff = max(0.0, dot(vec3(nxy, nz), L));
        float rz = 2.0 * diff * nz - L.z;
        specAdd = pow(max(0.0, rz), 20.0) * 0.6;
        shadeMul = 0.2 + 0.8 * diff;
    } else if (shape == 3) {
        // 3: Burbuja (anillo fino + reflejo desplazado en -0.4, -0.4).
        float d = length(vLocal);
        float ring = max(0.0, 1.0 - pow((d - 0.9) / 0.12, 2.0));
        float hl = max(0.0, 1.0 - (pow(vLocal.x + 0.4, 2.0) + pow(vLocal.y + 0.4, 2.0)) / 0.04);
        cov = min(1.0, (d <= 1.0 ? 0.12 : 0.0) + ring * 0.8 + hl);
    } else if (shape == 4) {
        // 4: Estrella de 4 puntas.
        float d = length(vLocal);
        float core = pow(max(0.0, 1.0 - d), 2.0);
        float sx = max(0.0, 1.0 - abs(vLocal.x)) * max(0.0, 1.0 - abs(vLocal.y) * 6.0);
        float sy = max(0.0, 1.0 - abs(vLocal.y)) * max(0.0, 1.0 - abs(vLocal.x) * 6.0);
        cov = min(1.0, core + sx + sy);
    } else if (shape == 5) {
        // 5: Cuadrado rotado (e = 0.75).
        float rPx = max(vLook.y * 0.5, 0.5);
        float e = 0.75;
        cov = clamp((e - abs(vLocal.x)) * rPx + 0.5, 0.0, 1.0)
            * clamp((e - abs(vLocal.y)) * rPx + 0.5, 0.0, 1.0);
    } else {
        // 6: Triángulo equilátero rotado (3 semiplanos a 90°, 210°, 330°).
        float rPx = max(vLook.y * 0.5, 0.5);
        float m = min(min(0.5 - dot(vLocal, vec2(0.0, 1.0)),
                          0.5 - dot(vLocal, vec2(-0.8660254, -0.5))),
                      0.5 - dot(vLocal, vec2(0.8660254, -0.5)));
        cov = clamp(m * rPx + 0.5, 0.0, 1.0);
    }

    // Vida: nace subiendo rápido (10 % de la vida), muere desvaneciéndose
    // con la edad al cuadrado (cae pronto, no al filo).
    float age = vLook.x;
    float fadeIn = smoothstep(0.0, 0.1, age);
    float fadeOut = (1.0 - age) * (1.0 - age);
    // Variación de brillo por partícula (seedF 0..1): 50..100 %.
    float a = cov * fadeIn * fadeOut * pc.tint.a * (0.5 + 0.5 * vLook.w);

    // Color base: tinte propio o mezcla con el color de la capa en el nacimiento.
    vec3 baseRgb = pc.tint.rgb;
    if (inheritColor > 1e-5) {
        vec4 lc = texture(layerTex, clamp(vBirthUv, vec2(0.0), vec2(1.0)));
        vec3 layerRgb = lc.a > 1e-4 ? clamp(lc.rgb / lc.a, 0.0, 1.0) : pc.tint.rgb;
        baseRgb = mix(pc.tint.rgb, layerRgb, inheritColor);
    }

    vec3 finalRgb = clamp(baseRgb * shadeMul + vec3(specAdd), 0.0, 1.0);
    outColor = vec4(finalRgb * a, a);
}
