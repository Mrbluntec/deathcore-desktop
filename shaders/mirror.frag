#version 450
layout(set = 0, binding = 0) uniform sampler2D inputTex;
layout(push_constant) uniform Push {
    float mode;      // 0 = Horizontal, 1 = Vertical, 2 = 4-way Quad
    float offset;    // Offset del eje de simetría (0.5 = centro)
} pc;
layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 outColor;

void main() {
    vec2 uv = vUv;
    int m = int(pc.mode + 0.5);
    float center = pc.offset;
    if (center <= 0.001) center = 0.5;

    if (m == 0) {
        if (uv.x > center) uv.x = 2.0 * center - uv.x;
    } else if (m == 1) {
        if (uv.y > center) uv.y = 2.0 * center - uv.y;
    } else {
        if (uv.x > center) uv.x = 2.0 * center - uv.x;
        if (uv.y > center) uv.y = 2.0 * center - uv.y;
    }
    uv = clamp(uv, 0.0, 1.0);
    outColor = texture(inputTex, uv);
}
