#version 450
// Unsharp mask clásico: centro*(1+4k) - vecinos*k, k=amount. textureSize()
// da el texel exacto sin necesitar push constant de resolución.
layout(set = 0, binding = 0) uniform sampler2D inputTex;
layout(push_constant) uniform Push {
    float amount; // 0 = sin efecto, ~0.5-2.0 rango útil
} pc;
layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 outColor;
void main() {
    vec2 texel = 1.0 / vec2(textureSize(inputTex, 0));
    vec4 center = texture(inputTex, vUv);
    vec4 up    = texture(inputTex, vUv + vec2(0.0, -texel.y));
    vec4 down  = texture(inputTex, vUv + vec2(0.0,  texel.y));
    vec4 left  = texture(inputTex, vUv + vec2(-texel.x, 0.0));
    vec4 right = texture(inputTex, vUv + vec2( texel.x, 0.0));
    vec4 laplacian = center * 4.0 - up - down - left - right;
    outColor = vec4(clamp(center.rgb + laplacian.rgb * pc.amount, 0.0, 1.0), center.a);
}
