#version 450
layout(set = 0, binding = 0) uniform sampler2D inputTex;
layout(push_constant) uniform Push {
    float intensity;
    float smoothness;
    float roundness;
} pc;
layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 outColor;
void main() {
    vec4 c = texture(inputTex, vUv);
    vec2 d = (vUv - 0.5) * 2.0;
    float dist = length(d * vec2(pc.roundness, 1.0 / pc.roundness));
    float v = 1.0 - smoothstep(1.0 - pc.smoothness, 1.0, dist * pc.intensity);
    outColor = vec4(c.rgb * v, c.a);
}
