#version 450
// Blanco y negro con intensidad (mezcla con el color original) y contraste
// propio de la curva de tono, para no depender de encadenar color_grade.
layout(set = 0, binding = 0) uniform sampler2D inputTex;
layout(push_constant) uniform Push {
    float intensity; // 0 = color original, 1 = B&N completo
    float contrast;  // 1.0 = neutro, aplicado sobre la luma
} pc;
layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 outColor;
void main() {
    vec4 c = texture(inputTex, vUv);
    float luma = dot(c.rgb, vec3(0.299, 0.587, 0.114));
    luma = clamp((luma - 0.5) * pc.contrast + 0.5, 0.0, 1.0);
    vec3 bw = vec3(luma);
    outColor = vec4(mix(c.rgb, bw, clamp(pc.intensity, 0.0, 1.0)), c.a);
}
