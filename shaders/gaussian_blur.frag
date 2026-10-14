#version 450
// Blur separable 9-tap: pasada H (1/w,0) luego V (0,1/h)
layout(set = 0, binding = 0) uniform sampler2D inputTex;
layout(push_constant) uniform Push { vec2 direction; float radius; } pc;
layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 outColor;
void main() {
    const float w[5] = float[](0.227027, 0.1945946, 0.1216216, 0.054054, 0.016216);
    vec4 c = texture(inputTex, vUv) * w[0];
    for (int i = 1; i < 5; ++i) {
        vec2 off = pc.direction * float(i) * pc.radius;
        c += texture(inputTex, vUv + off) * w[i];
        c += texture(inputTex, vUv - off) * w[i];
    }
    outColor = c;
}
