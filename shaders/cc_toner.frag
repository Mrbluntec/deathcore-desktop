#version 450
// CC Toner / Tritone (After Effects CycoreFX): mapeo tonal cinematográfico
// (sombras, medios tonos y luces) con mezcla ajustable.
layout(set = 0, binding = 0) uniform sampler2D inputTex;
layout(push_constant) uniform Params {
    layout(offset = 0)  float blend;     // mezcla efecto (0..1)
    layout(offset = 4)  float warmth;    // equilibrio cálido/frío (-1..1)
    layout(offset = 8)  float hueShift;  // rotación cromática de medios tonos (-1..1)
    layout(offset = 12) float contrast;  // contraste tonal (0.5..2.0)
} pc;
layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 outColor;

vec3 palette(float t) {
    vec3 c0 = vec3(0.54, 0.36, 0.96);
    vec3 c1 = vec3(0.03, 0.84, 0.63);
    vec3 c2 = vec3(0.98, 0.62, 0.24);
    return clamp(0.55 + 0.45 * cos(6.2831853 * (t * 0.5 + vec3(0.0, 0.33, 0.67))) * mix(c0, c1, 0.5) + c2 * 0.15, vec3(0.0), vec3(1.0));
}

void main() {
    vec4 src = texture(inputTex, vUv);
    if (src.a <= 1e-4) {
        outColor = src;
        return;
    }
    vec3 straight = src.rgb / src.a;
    float luma = clamp(dot(straight, vec3(0.2126, 0.7152, 0.0722)), 0.0, 1.0);
    luma = clamp((luma - 0.5) * max(0.25, pc.contrast) + 0.5, 0.0, 1.0);

    vec3 shadowCol = mix(vec3(0.05, 0.07, 0.16), vec3(0.14, 0.06, 0.09), pc.warmth * 0.5 + 0.5);
    vec3 midBase   = palette(pc.hueShift * 0.5 + 0.5);
    vec3 midCol    = mix(midBase, vec3(0.92, 0.55, 0.28), max(0.0, pc.warmth) * 0.55);
    vec3 highCol   = mix(vec3(0.86, 0.94, 1.0), vec3(1.0, 0.95, 0.84), pc.warmth * 0.5 + 0.5);

    vec3 toned = luma < 0.5
        ? mix(shadowCol, midCol, luma * 2.0)
        : mix(midCol, highCol, (luma - 0.5) * 2.0);

    vec3 finalStraight = mix(straight, toned, clamp(pc.blend, 0.0, 1.0));
    outColor = vec4(clamp(finalStraight * src.a, vec3(0.0), vec3(4.0)), src.a);
}
