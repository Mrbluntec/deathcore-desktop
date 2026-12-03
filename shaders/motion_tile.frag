#version 450
// Motion Tile (porte de EffectCraft stylize2.rs :: motion_tile).
//
// Repite la capa como mosaico desplazable con centro, porcentaje de ancho/alto,
// espejado alterno en bordes y desfase angular por filas o columnas.
layout(set = 0, binding = 0) uniform sampler2D inputTex;
layout(push_constant) uniform Params {
    layout(offset = 0)  float tileCenterX;     // centro normalizado X (0..1)
    layout(offset = 4)  float tileCenterY;     // centro normalizado Y (0..1)
    layout(offset = 8)  float tileWidth;       // ancho de baldosa en % (5..200)
    layout(offset = 12) float tileHeight;      // alto de baldosa en % (5..200)
    layout(offset = 16) float mirrorEdges;     // 1 = invertir celdas impares, 0 = repetir directo
    layout(offset = 20) float phase;           // desfase entre filas/columnas, grados (-360..360)
    layout(offset = 24) float horizontalPhase; // 1 = desfase horizontal por fila, 0 = vertical
} pc;
layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 outColor;

void main() {
    float tw = max(0.02, pc.tileWidth / 100.0);
    float th = max(0.02, pc.tileHeight / 100.0);
    float tx = (vUv.x - pc.tileCenterX) / tw + 0.5;
    float ty = (vUv.y - pc.tileCenterY) / th + 0.5;
    float ph = pc.phase / 360.0;
    if (pc.horizontalPhase >= 0.5) {
        tx += ph * floor(ty);
    } else {
        ty += ph * floor(tx);
    }
    float i = floor(tx);
    float j = floor(ty);
    float fx = tx - i;
    float fy = ty - j;
    if (pc.mirrorEdges >= 0.5) {
        if (abs(mod(i, 2.0) - 1.0) < 0.5) fx = 1.0 - fx;
        if (abs(mod(j, 2.0) - 1.0) < 0.5) fy = 1.0 - fy;
    }
    vec2 res = vec2(max(textureSize(inputTex, 0), ivec2(1)));
    vec2 pad = 0.5 / res;
    vec2 uv = clamp(vec2(fx, fy), pad, vec2(1.0) - pad);
    outColor = texture(inputTex, uv);
}
