#version 450
// Distorsión de coordenadas UV alrededor de un centro — cubre el hueco real
// detectado en el análisis de assets/efectos de MogaPlay (categoría
// "distorsión UV", ~88 templates: u_uvParam0..4 / u_TexuvDist). Un solo
// parámetro `strength` cubre tanto fisheye (strength > 0, abombado) como
// pinch/pellizco (strength < 0, cóncavo) — ambos son la misma familia de
// warp radial, solo con signo opuesto, así que un shader basta para los dos
// looks en vez de duplicar código.
layout(set = 0, binding = 0) uniform sampler2D inputTex;
layout(push_constant) uniform Push {
    float strength; // -1..1 — negativo = pinch, positivo = fisheye/bulge
    float radius;   // 0..1, radio de influencia desde el centro
    float centerX;  // 0..1, UV
    float centerY;  // 0..1, UV
} pc;
layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 outColor;

void main() {
    vec2 center = vec2(pc.centerX, pc.centerY);
    vec2 d = vUv - center;
    float dist = length(d);
    float r = max(pc.radius, 0.0001);

    vec2 uv = vUv;
    if (dist < r) {
        float norm = dist / r;
        // Warp suave: en norm=0 no hay distorsión, crece hacia el borde del
        // radio y se apaga fuera de él (sin discontinuidad visible).
        float factor = pow(norm, 2.0) * pc.strength;
        vec2 offset = d * factor;
        uv = center + d - offset;
    }

    if (uv.x < 0.0 || uv.x > 1.0 || uv.y < 0.0 || uv.y > 1.0) {
        outColor = vec4(0.0, 0.0, 0.0, 1.0);
        return;
    }
    outColor = texture(inputTex, uv);
}
