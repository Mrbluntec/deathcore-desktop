#version 450
// Bleach Bypass / Revelado Plateado
// Proceso de retención de plata: alto contraste de luminancia con desaturación metálica profunda
layout(set = 0, binding = 0) uniform sampler2D inputTex;
layout(push_constant) uniform Push {
    float intensity; // 0.0 .. 1.0
} pc;
layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 outColor;

vec3 bleachBypass(vec3 rgb) {
    float luma = dot(rgb, vec3(0.2126, 0.7152, 0.0722));
    vec3 luma3 = vec3(luma);
    
    // Mezcla Overlay / Hard Light de la luminancia sobre el color base
    vec3 blend;
    for (int i = 0; i < 3; i++) {
        if (luma < 0.5) {
            blend[i] = 2.0 * rgb[i] * luma;
        } else {
            blend[i] = 1.0 - 2.0 * (1.0 - rgb[i]) * (1.0 - luma);
        }
    }
    
    // Desaturación parcial metálica
    vec3 result = mix(blend, luma3, 0.35);
    return clamp(result, 0.0, 1.0);
}

void main() {
    vec4 base = texture(inputTex, vUv);
    vec3 graded = bleachBypass(base.rgb);
    outColor = vec4(mix(base.rgb, graded, clamp(pc.intensity, 0.0, 1.0)), base.a);
}
