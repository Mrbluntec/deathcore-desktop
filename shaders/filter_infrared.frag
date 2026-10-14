#version 450
// Infrarrojo B&W (Efecto Wood)
// Convierte clorofila/vegetación en blanco brillante etéreo mientras oscurece cielos y agua
layout(set = 0, binding = 0) uniform sampler2D inputTex;
layout(push_constant) uniform Push {
    float intensity; // 0.0 .. 1.0
} pc;
layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 outColor;

void main() {
    vec4 base = texture(inputTex, vUv);
    vec3 rgb = base.rgb;
    
    // Detección de follaje/vegetación (Green/Red dominante sobre Blue)
    float foliage = clamp((rgb.g + rgb.r * 0.5 - rgb.b * 1.5), 0.0, 1.0);
    // Detección de cielo/agua (Blue dominante sobre Red/Green)
    float skyWater = clamp((rgb.b - (rgb.r + rgb.g) * 0.5), 0.0, 1.0);
    
    float luma = dot(rgb, vec3(0.299, 0.587, 0.114));
    
    // Infrarrojo: vegetación se eleva al blanco, cielo se oscurece al negro
    float irLuma = luma + foliage * 0.55 - skyWater * 0.45;
    irLuma = clamp(irLuma, 0.0, 1.0);
    
    // Curva de alto contraste infrarrojo
    irLuma = smoothstep(0.08, 0.92, irLuma);
    vec3 irColor = vec3(irLuma);
    
    outColor = vec4(mix(base.rgb, irColor, clamp(pc.intensity, 0.0, 1.0)), base.a);
}
