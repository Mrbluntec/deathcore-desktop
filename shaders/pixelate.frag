#version 450
// Mosaico: cuantiza uv a una grilla de pixelSize texeles (mínimo 1 = sin
// efecto). textureSize() evita tener que pasar resolución por push constant.
layout(set = 0, binding = 0) uniform sampler2D inputTex;
layout(push_constant) uniform Push {
    float pixelSize; // en texeles; 1 = sin efecto, valores altos = más mosaico
} pc;
layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 outColor;
void main() {
    vec2 res = vec2(textureSize(inputTex, 0));
    float block = max(pc.pixelSize, 1.0);
    vec2 grid = block / res;
    vec2 snapped = (floor(vUv / grid) + 0.5) * grid;
    outColor = texture(inputTex, snapped);
}
