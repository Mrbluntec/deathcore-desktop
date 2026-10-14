#version 450
// DuoTone — Mapeo bicolor cinematográfico (sombras / altas luces)
layout(set = 0, binding = 0) uniform sampler2D inputTex;
layout(push_constant) uniform Push {
    float r1; float g1; float b1; // Color Sombras (Dark Tone)
    float r2; float g2; float b2; // Color Luces (Light Tone)
} pc;
layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 outColor;

void main() {
    vec4 base = texture(inputTex, vUv);
    float luma = dot(base.rgb, vec3(0.2126, 0.7152, 0.0722));
    
    // Curva S suave para contraste bicolor
    float curvedLuma = smoothstep(0.05, 0.95, luma);
    
    vec3 darkColor = vec3(pc.r1, pc.g1, pc.b1);
    vec3 lightColor = vec3(pc.r2, pc.g2, pc.b2);
    
    vec3 duotone = mix(darkColor, lightColor, curvedLuma);
    outColor = vec4(duotone, base.a);
}
