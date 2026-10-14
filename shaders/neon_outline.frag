#version 450
// Neon Outline — Contorno de bordes Sobel con resplandor neón personalizable
layout(set = 0, binding = 0) uniform sampler2D inputTex;
layout(push_constant) uniform Push {
    float thickness; // Grosor/Intensidad de borde (0.5 .. 3.0)
    float r;         // Color Neón R
    float g;         // Color Neón G
    float b;         // Color Neón B
} pc;
layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 outColor;

void main() {
    vec2 uv = vUv;
    // Texel real de la textura (no hardcodeado): mismo criterio que
    // edge_detect.frag — el grosor del contorno debe escalar con la resolución
    // real del render, no con un 1080×1920 fijo.
    vec2 texel = 1.0 / vec2(textureSize(inputTex, 0));
    if (texel.x <= 0.0 || texel.y <= 0.0) texel = vec2(1.0 / 1080.0, 1.0 / 1920.0);
    texel *= pc.thickness;
    
    // Sobel horizontal & vertical
    float gx = 0.0;
    float gy = 0.0;
    
    float lum[9];
    int idx = 0;
    for (int y = -1; y <= 1; y++) {
        for (int x = -1; x <= 1; x++) {
            vec3 c = texture(inputTex, clamp(uv + vec2(float(x), float(y)) * texel, 0.0, 1.0)).rgb;
            lum[idx++] = dot(c, vec3(0.299, 0.587, 0.114));
        }
    }
    
    gx = -lum[0] - 2.0 * lum[3] - lum[6] + lum[2] + 2.0 * lum[5] + lum[8];
    gy = -lum[0] - 2.0 * lum[1] - lum[2] + lum[6] + 2.0 * lum[7] + lum[8];
    
    float edge = sqrt(gx * gx + gy * gy);
    edge = smoothstep(0.1, 0.6, edge);
    
    vec4 base = texture(inputTex, uv);
    vec3 neon = vec3(pc.r, pc.g, pc.b) * edge * 2.2;
    
    outColor = vec4(clamp(base.rgb * 0.2 + neon, 0.0, 1.0), base.a);
}
