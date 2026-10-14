#version 450
// Kodak Portra 400 Film Stock Emulation
// Curva S analógica suave, sombras levantadas (lifted matte blacks), tonos de piel cálidos y verdes atenuados
layout(set = 0, binding = 0) uniform sampler2D inputTex;
layout(push_constant) uniform Push {
    float intensity; // 0.0 .. 1.0 (mezcla de efecto)
} pc;
layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 outColor;

vec3 portraGrade(vec3 rgb) {
    // 1. Curva de tono de película analógica (Lift blacks, compress highlights)
    rgb = pow(rgb, vec3(0.92));
    rgb = rgb * 0.88 + 0.04; // Lifted blacks característico de Portra
    
    // 2. Matiz cálido en pieles y medios tonos
    float luma = dot(rgb, vec3(0.299, 0.587, 0.114));
    vec3 warmShift = vec3(0.04, 0.015, -0.025);
    rgb += warmShift * smoothstep(0.1, 0.7, luma) * (1.0 - smoothstep(0.7, 1.0, luma));
    
    // 3. Atenuación sutil de verdes chillones (Portra Green)
    if (rgb.g > rgb.r && rgb.g > rgb.b) {
        rgb.g = mix(rgb.g, (rgb.r + rgb.b) * 0.5, 0.15);
    }
    
    return clamp(rgb, 0.0, 1.0);
}

void main() {
    vec4 base = texture(inputTex, vUv);
    vec3 graded = portraGrade(base.rgb);
    outColor = vec4(mix(base.rgb, graded, clamp(pc.intensity, 0.0, 1.0)), base.a);
}
