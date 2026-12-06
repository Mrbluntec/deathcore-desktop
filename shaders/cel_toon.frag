#version 450
// Cartoon / Cel Shading (After Effects Cartoon): cuantización de color por bandas
// + contorno de tinta Sobel sobre bordes de luminancia y alfa.
layout(set = 0, binding = 0) uniform sampler2D inputTex;
layout(push_constant) uniform Params {
    layout(offset = 0)  float levels;        // bandas de color (2..12)
    layout(offset = 4)  float edgeStrength;  // grosor/fuerza de línea de tinta (0..2.5)
    layout(offset = 8)  float edgeThreshold; // umbral de detección de borde (0.05..0.8)
    layout(offset = 12) float saturation;    // impulso de saturación cómic (0.5..2.0)
} pc;
layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 outColor;

float lumAt(vec2 uv) {
    vec4 s = texture(inputTex, clamp(uv, vec2(0.0), vec2(1.0)));
    return dot(s.rgb, vec3(0.299, 0.587, 0.114)) + s.a * 0.25;
}

void main() {
    vec4 src = texture(inputTex, vUv);
    if (src.a <= 1e-4) {
        outColor = src;
        return;
    }
    vec2 res = vec2(max(textureSize(inputTex, 0), ivec2(1)));
    vec2 px = 1.5 / res;

    float gx = lumAt(vUv + vec2(px.x, 0.0)) - lumAt(vUv - vec2(px.x, 0.0));
    float gy = lumAt(vUv + vec2(0.0, px.y)) - lumAt(vUv - vec2(0.0, px.y));
    float grad = length(vec2(gx, gy)) * 3.0;
    float edge = smoothstep(pc.edgeThreshold * 0.5, pc.edgeThreshold, grad) * clamp(pc.edgeStrength, 0.0, 2.5);

    vec3 straight = src.rgb / src.a;
    float lv = max(2.0, floor(pc.levels + 0.5));
    vec3 cel = floor(straight * lv + 0.5) / lv;

    float gray = dot(cel, vec3(0.299, 0.587, 0.114));
    cel = mix(vec3(gray), cel, clamp(pc.saturation, 0.0, 2.0));
    cel *= clamp(1.0 - edge, 0.0, 1.0);

    outColor = vec4(clamp(cel * src.a, vec3(0.0), vec3(4.0)), src.a);
}
