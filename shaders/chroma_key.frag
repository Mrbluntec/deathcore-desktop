#version 450
// Chroma key en espacio CbCr (inmune a sombras/luma) + despill
layout(set = 0, binding = 0) uniform sampler2D inputTex;
layout(push_constant) uniform Push {
    vec3  keyColor;              // std430: offset 0, ocupa 12B; alineado a 16B
    layout(offset=16) float similarity;  // offset 16 (tras _pad0 de 4B en C++)
    float smoothness;
    float spill;
} pc;
layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 outColor;

vec3 rgb2ycbcr(vec3 c) {
    return vec3( 0.299*c.r + 0.587*c.g + 0.114*c.b,
                -0.168736*c.r - 0.331264*c.g + 0.5*c.b,
                 0.5*c.r - 0.418688*c.g - 0.081312*c.b);
}

void main() {
    vec4 c = texture(inputTex, vUv);
    float d = distance(rgb2ycbcr(c.rgb).yz, rgb2ycbcr(pc.keyColor).yz);
    float alpha = smoothstep(pc.similarity, pc.similarity + pc.smoothness, d);

    // despill: el canal del key no supera el promedio de los otros dos
    float limit = (c.r + c.b) * 0.5;
    vec3 despilled = vec3(c.r, mix(c.g, min(c.g, limit), pc.spill), c.b);

    outColor = vec4(despilled * alpha, alpha); // premultiplied: blend directo
}
