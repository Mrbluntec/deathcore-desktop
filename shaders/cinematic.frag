#version 450
// Filtro "Cinematográfico": vira sombras hacia teal y luces hacia naranja
// (look estándar de gradado tipo Hollywood, no una fórmula propietaria),
// implementación propia y más simple que un grafo de curvas completo: separa
// el pixel en luminancia + desvío de color por canal según qué tan oscuro/
// claro es, igual patrón mix(original, transformado, intensity) que sepia.frag
// y black_white.frag.
layout(set = 0, binding = 0) uniform sampler2D inputTex;
layout(push_constant) uniform Push {
    float intensity; // 0 = color original, 1 = look completo
} pc;
layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 outColor;
void main() {
    vec4 c = texture(inputTex, vUv);
    float luma = dot(c.rgb, vec3(0.299, 0.587, 0.114));
    // Sombras (luma bajo) empujadas a teal (cian-verdoso); luces (luma alto)
    // empujadas a naranja. smoothstep evita un corte duro entre ambas zonas.
    float shadowW = 1.0 - smoothstep(0.15, 0.55, luma);
    float highlightW = smoothstep(0.45, 0.85, luma);
    vec3 teal   = vec3(-0.06, 0.02, 0.08);
    vec3 orange = vec3(0.08, 0.02, -0.06);
    vec3 graded = c.rgb + teal * shadowW + orange * highlightW;
    graded = clamp((graded - 0.5) * 1.08 + 0.5, 0.0, 1.0); // leve boost de contraste
    outColor = vec4(mix(c.rgb, graded, clamp(pc.intensity, 0.0, 1.0)), c.a);
}
