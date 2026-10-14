#version 450
// Old Film 8mm — Película retro: grano orgánico, rayas de celuloide y tono sepia envejecido
layout(set = 0, binding = 0) uniform sampler2D inputTex;
layout(push_constant) uniform Push {
    float intensity; // Intensidad del efecto (0.0 .. 1.0)
    float scratches; // Densidad de rayas (0.0 .. 1.0)
    float uTime;     // Tiempo
} pc;
layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 outColor;

float hash(vec2 p) {
    return fract(sin(dot(p, vec2(12.9898, 78.233))) * 43758.5453);
}

void main() {
    vec2 uv = vUv;
    vec4 base = texture(inputTex, uv);
    
    // Tono sepia vintage
    vec3 sepia;
    sepia.r = dot(base.rgb, vec3(0.393, 0.769, 0.189));
    sepia.g = dot(base.rgb, vec3(0.349, 0.686, 0.168));
    sepia.b = dot(base.rgb, vec3(0.272, 0.534, 0.131));
    
    // Grano dinámico
    float grain = (hash(uv + vec2(pc.uTime * 17.1, pc.uTime * 43.7)) - 0.5) * 0.18 * pc.intensity;
    
    // Rayas verticales intermitentes de celuloide
    float scratch = 0.0;
    float scratchSeed = floor(pc.uTime * 12.0);
    float scratchX = hash(vec2(scratchSeed, 1.0));
    if (abs(uv.x - scratchX) < 0.0015 * pc.scratches) {
        scratch = (hash(vec2(uv.y * 100.0, pc.uTime)) > 0.3) ? 0.35 : 0.0;
    }
    
    // Viñeta orgánica de proyector
    vec2 centered = uv - vec2(0.5);
    float vignette = 1.0 - dot(centered, centered) * 1.3 * pc.intensity;
    vignette = clamp(vignette, 0.0, 1.0);
    
    vec3 finalColor = mix(base.rgb, sepia, pc.intensity * 0.85);
    finalColor = (finalColor + grain + scratch) * vignette;
    
    outColor = vec4(clamp(finalColor, 0.0, 1.0), base.a);
}
