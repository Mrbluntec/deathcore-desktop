#version 450
// Anime Aesthetic / Makoto Shinkai Style
// Cielos cian/turquesa vibrantes, vegetación esmeralda brillante y tonos de piel limpios
layout(set = 0, binding = 0) uniform sampler2D inputTex;
layout(push_constant) uniform Push {
    float intensity; // 0.0 .. 1.0
} pc;
layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 outColor;

vec3 animeGrade(vec3 rgb) {
    // 1. Realce selectivo de cielo (azules virados a cian vibrante)
    if (rgb.b > rgb.r * 1.1) {
        rgb.g = min(1.0, rgb.g * 1.25);
        rgb.b = min(1.0, rgb.b * 1.15);
    }
    
    // 2. Realce de vegetación
    if (rgb.g > rgb.b && rgb.g > rgb.r) {
        rgb.g = min(1.0, rgb.g * 1.3);
        rgb.r = min(1.0, rgb.r * 1.1);
    }
    
    // 3. Boost general de saturación y claridad luminosa
    float luma = dot(rgb, vec3(0.299, 0.587, 0.114));
    rgb = mix(vec3(luma), rgb, 1.4);
    
    // 4. Medios tonos ligeramente elevados (look anime ilustrado)
    rgb = pow(clamp(rgb, 0.0, 1.0), vec3(0.9));
    
    return clamp(rgb, 0.0, 1.0);
}

void main() {
    vec4 base = texture(inputTex, vUv);
    vec3 graded = animeGrade(base.rgb);
    outColor = vec4(mix(base.rgb, graded, clamp(pc.intensity, 0.0, 1.0)), base.a);
}
