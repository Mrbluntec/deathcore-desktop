#version 450
layout(set = 0, binding = 0) uniform sampler2D inputTex;
layout(push_constant) uniform Push {
    float intensity; // Intensidad de bordes (0.5..3.0)
    float mixBg;     // 0.0 = fondo negro neón, 1.0 = overlay sobre video
    float r;         // Color Neón R
    float g;         // Color Neón G
    float b;         // Color Neón B
} pc;
layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 outColor;

void main() {
    vec2 texel = 1.0 / vec2(textureSize(inputTex, 0));
    if (texel.x <= 0.0 || texel.y <= 0.0) texel = vec2(1.0 / 1080.0, 1.0 / 1920.0);

    vec3 c00 = texture(inputTex, vUv + vec2(-texel.x, -texel.y)).rgb;
    vec3 c01 = texture(inputTex, vUv + vec2(-texel.x, 0.0)).rgb;
    vec3 c02 = texture(inputTex, vUv + vec2(-texel.x,  texel.y)).rgb;
    vec3 c10 = texture(inputTex, vUv + vec2(0.0, -texel.y)).rgb;
    vec3 c12 = texture(inputTex, vUv + vec2(0.0,  texel.y)).rgb;
    vec3 c20 = texture(inputTex, vUv + vec2( texel.x, -texel.y)).rgb;
    vec3 c21 = texture(inputTex, vUv + vec2( texel.x, 0.0)).rgb;
    vec3 c22 = texture(inputTex, vUv + vec2( texel.x,  texel.y)).rgb;

    vec3 lumW = vec3(0.299, 0.587, 0.114);
    float l00 = dot(c00, lumW); float l01 = dot(c01, lumW); float l02 = dot(c02, lumW);
    float l10 = dot(c10, lumW); float l12 = dot(c12, lumW);
    float l20 = dot(c20, lumW); float l21 = dot(c21, lumW); float l22 = dot(c22, lumW);

    float gx = (l20 + 2.0 * l21 + l22) - (l00 + 2.0 * l01 + l02);
    float gy = (l02 + 2.0 * l12 + l22) - (l00 + 2.0 * l10 + l20);
    float edge = sqrt(gx * gx + gy * gy) * pc.intensity;

    vec3 neon = vec3(pc.r, pc.g, pc.b);
    if (length(neon) < 0.01) neon = vec3(0.3, 0.9, 1.0);

    vec4 orig = texture(inputTex, vUv);
    vec3 finalRgb = mix(neon * edge, orig.rgb + neon * edge * 0.8, pc.mixBg);
    outColor = vec4(clamp(finalRgb, 0.0, 1.0), orig.a);
}
