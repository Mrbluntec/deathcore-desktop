#version 450
// Shuffle de canales — intercambia los canales de color.
// Devuelve un canal en otro: R←G, G←B, B←R (o el inverso). Es el "shuffle" de
// After Effects: una forma rápida de falsear el color sin tocar las ruedas.
layout(set = 0, binding = 0) uniform sampler2D inputTex;
layout(push_constant) uniform Push {
    float order;   // 0 = R←G,G←B,B←R · 1 = R←B,G←R,B←G
} pc;
layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 outColor;

void main() {
    vec4 src = texture(inputTex, vUv);
    vec3 c;
    if (pc.order < 0.5) {
        c = vec3(src.g, src.b, src.r);   // R←G, G←B, B←R
    } else {
        c = vec3(src.b, src.r, src.g);   // R←B, G←R, B←G
    }
    outColor = vec4(c, src.a);
}
