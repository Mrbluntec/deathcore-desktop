#version 450
// Time Difference (After Effects Time › Time Difference) — calcula la
// diferencia temporal entre el fotograma actual (`inputTex`) y el fotograma de
// referencia (`neighbourTex`), resaltando las siluetas en movimiento.
layout(set = 0, binding = 0) uniform sampler2D inputTex;     // fotograma actual
layout(set = 0, binding = 1) uniform sampler2D neighbourTex; // fotograma vecino
layout(push_constant) uniform Params {
    layout(offset = 0)  float contrast;    // ganancia de la diferencia (0..10)
    layout(offset = 4)  float absolute;    // 1 = |cur - ref|, 0 = con signo centrada en 0.5
    layout(offset = 8)  float mixOriginal; // 0..1 mezcla con la imagen original
    layout(offset = 12) float hasAux;      // 1 si neighbourTex es otro fotograma, 0 si es imagen fija
} pc;
layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 outColor;

void main() {
    vec4 cur = texture(inputTex, vUv);
    vec2 res = vec2(max(textureSize(inputTex, 0), ivec2(1)));
    // Si la fuente es una imagen fija sin fotograma vecino distinto, desplazamos
    // 2 píxeles la referencia para mostrar los bordes de movimiento potencial.
    vec2 refUv = pc.hasAux > 0.5 ? vUv : clamp(vUv + vec2(2.0) / res, vec2(0.0), vec2(1.0));
    vec4 ref = texture(neighbourTex, refUv);

    float c = max(0.0, pc.contrast);
    vec3 d = cur.rgb - ref.rgb;
    vec3 diffColor = pc.absolute > 0.5
        ? clamp(abs(d) * c, 0.0, 1.0)
        : clamp(vec3(0.5) + d * 0.5 * c, 0.0, 1.0);

    float m = clamp(pc.mixOriginal, 0.0, 1.0);
    vec3 rgb = mix(diffColor, clamp(cur.rgb * 0.35 + diffColor, 0.0, 1.0), m);
    outColor = vec4(rgb, cur.a);
}
