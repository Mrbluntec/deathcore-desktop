#version 450
// Brush Strokes (porte de EffectCraft stylize2.rs :: brush_strokes).
//
// Estilización pictórica por celdas con ángulo, tamaño de brocha, longitud de
// trazo, densidad, aleatoriedad y cadencia animada opcional (animateFps).
layout(set = 0, binding = 0) uniform sampler2D inputTex;
layout(push_constant) uniform Params {
    layout(offset = 0)  float strokeAngle;      // ángulo base del trazo, grados
    layout(offset = 4)  float brushSize;        // tamaño del pincel, px
    layout(offset = 8)  float strokeLength;     // longitud de pincelada, px
    layout(offset = 12) float strokeDensity;    // probabilidad de pintar celda (0..1)
    layout(offset = 16) float strokeRandomness; // variación aleatoria de ángulo (0..1)
    layout(offset = 20) float animateFps;       // cadencia de ebullición (0 = estático)
    layout(offset = 24) float blendOriginal;    // mezcla con imagen original (0..1)
    layout(offset = 28) float timeSec;          // tiempo del fotograma, segundos
} pc;
layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 outColor;

float hashCell(ivec2 cell, uint seed, float frameSeed) {
    uint x = uint(cell.x);
    uint y = uint(cell.y);
    uint f = uint(int(frameSeed));
    uint h = x * 747796405u + y * 2891336453u + seed * 374761393u + f * 668265263u + 1442695041u;
    h = ((h >> ((h >> 28u) + 4u)) ^ h) * 277803737u;
    h = (h >> 22u) ^ h;
    return float(h & 0x00FFFFFFu) / 16777216.0;
}

void main() {
    vec2 res = vec2(max(textureSize(inputTex, 0), ivec2(1)));
    vec2 px = vUv * res;
    float bSize = max(0.5, pc.brushSize);
    float cell = max(1.0, bSize * 2.0);
    ivec2 cIdx = ivec2(floor(px / cell));
    float frameSeed = pc.animateFps > 0.05 ? floor(pc.timeSec * pc.animateFps) : 0.0;

    float h0 = hashCell(cIdx, 11u, frameSeed);
    float h1 = hashCell(cIdx, 23u, frameSeed);
    float h2 = hashCell(cIdx, 37u, frameSeed);
    float h3 = hashCell(cIdx, 53u, frameSeed);

    float a = radians(pc.strokeAngle + (h0 - 0.5) * pc.strokeRandomness * 60.0);
    float len = max(0.0, pc.strokeLength) * (0.5 + h1);
    vec2 dir = vec2(sin(a), -cos(a));
    float jit = (h2 - 0.5) * bSize;
    vec2 basePx = px + vec2(-dir.y, dir.x) * jit;

    int n = clamp(int(ceil(len)), 1, 16);
    vec4 acc = vec4(0.0);
    vec2 pad = 0.5 / res;
    for (int i = 0; i < 16; ++i) {
        if (i >= n) break;
        float t = (n == 1) ? 0.0 : (float(i) / float(n - 1) - 0.5) * len;
        vec2 uv = clamp((basePx + dir * t) / res, pad, vec2(1.0) - pad);
        acc += texture(inputTex, uv);
    }
    vec4 stroke = acc / float(n);
    vec4 orig = texture(inputTex, vUv);
    float m = h3 < clamp(pc.strokeDensity, 0.0, 1.0) ? 1.0 : 0.0;
    vec4 painted = mix(orig, stroke, m);
    outColor = mix(painted, orig, clamp(pc.blendOriginal, 0.0, 1.0));
}
