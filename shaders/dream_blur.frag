#version 450
// Dream Blur / Onírico — Desenfoque radial difuso suave con halo luminoso
layout(set = 0, binding = 0) uniform sampler2D inputTex;
layout(push_constant) uniform Push {
    float intensity; // Intensidad del blur y halo (0.0 .. 1.0)
    float glow;      // Resplandor onírico (0.0 .. 1.0)
} pc;
layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 outColor;

void main() {
    vec2 uv = vUv;
    vec4 base = texture(inputTex, uv);
    vec2 center = vec2(0.5, 0.5);
    vec2 toCenter = center - uv;
    
    vec4 blur = vec4(0.0);
    float totalWeight = 0.0;
    float stepDist = pc.intensity * 0.015;
    
    for (int i = 0; i < 8; i++) {
        float factor = float(i) * stepDist;
        vec2 sampleUv = uv + toCenter * factor;
        sampleUv = clamp(sampleUv, 0.0, 1.0);
        float weight = 1.0 - (float(i) / 8.0) * 0.5;
        blur += texture(inputTex, sampleUv) * weight;
        totalWeight += weight;
    }
    blur /= totalWeight;
    
    // Bloom / Halo onírico suave
    float luma = dot(blur.rgb, vec3(0.2126, 0.7152, 0.0722));
    vec3 dreamGlow = blur.rgb * smoothstep(0.4, 0.9, luma) * pc.glow * 0.8;
    
    vec3 mixedColor = mix(base.rgb, blur.rgb + dreamGlow, pc.intensity);
    outColor = vec4(clamp(mixedColor, 0.0, 1.0), base.a);
}
