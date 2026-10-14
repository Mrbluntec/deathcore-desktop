#version 450
// Filtro Sepia: matriz clásica de conversión RGB→sepia (coeficientes
// estándar de la industria, los mismos que usa cualquier motor de foto/video
// desde hace décadas — no es una fórmula propietaria de ninguna app), mezclada
// con el color original según "intensity". Misma forma que black_white.frag
// (mix(original, transformado, intensity)) para mantener consistencia de API
// entre los efectos de "Filtros".
layout(set = 0, binding = 0) uniform sampler2D inputTex;
layout(push_constant) uniform Push {
    float intensity; // 0 = color original, 1 = sepia completo
} pc;
layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 outColor;
void main() {
    vec4 c = texture(inputTex, vUv);
    vec3 sepia = vec3(
        dot(c.rgb, vec3(0.393, 0.769, 0.189)),
        dot(c.rgb, vec3(0.349, 0.686, 0.168)),
        dot(c.rgb, vec3(0.272, 0.534, 0.131))
    );
    outColor = vec4(mix(c.rgb, clamp(sepia, 0.0, 1.0), clamp(pc.intensity, 0.0, 1.0)), c.a);
}
