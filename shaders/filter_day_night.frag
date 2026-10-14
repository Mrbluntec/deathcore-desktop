#version 450
// Noche Americana / Day-for-Night Moonlight
// Convierte tomas diurnas en noche azulada profunda con reducción de exposición y realce especular
layout(set = 0, binding = 0) uniform sampler2D inputTex;
layout(push_constant) uniform Push {
    float intensity; // 0.0 .. 1.0
} pc;
layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 outColor;

vec3 dayForNight(vec3 rgb) {
    float luma = dot(rgb, vec3(0.2126, 0.7152, 0.0722));
    
    // 1. Reducción de exposición de luz diurna
    rgb *= 0.55;
    
    // 2. Tinte azul/cian lunar en sombras y medios tonos
    vec3 moonTint = vec3(0.12, 0.35, 0.85);
    vec3 night = mix(vec3(luma * 0.5), moonTint * luma * 1.6, 0.75);
    
    // 3. Contraste nocturno profundo (sombras aplastadas, luces de luna retenidas)
    night = pow(night, vec3(1.35));
    
    return clamp(night, 0.0, 1.0);
}

void main() {
    vec4 base = texture(inputTex, vUv);
    vec3 graded = dayForNight(base.rgb);
    outColor = vec4(mix(base.rgb, graded, clamp(pc.intensity, 0.0, 1.0)), base.a);
}
