#version 450
// ASCII / Pixel Lum Blocks — Mosaico rasterizado modulado por luminosidad
layout(set = 0, binding = 0) uniform sampler2D inputTex;
layout(push_constant) uniform Push {
    float blockSize; // Tamaño de bloque en pixels (4.0 .. 32.0)
    float contrast;  // Contraste del bloque (1.0 .. 2.0)
} pc;
layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 outColor;

void main() {
    // Resolución real de la textura (no hardcodeada): el preview renderiza a
    // escala interna adaptativa y el export a la resolución del proyecto, así
    // que 1080×1920 fijo distorsionaba el mosaico en cualquier otra resolución.
    vec2 res = vec2(textureSize(inputTex, 0));
    if (res.x <= 0.0 || res.y <= 0.0) res = vec2(1080.0, 1920.0);
    vec2 blocks = res / max(pc.blockSize, 2.0);
    vec2 blockUv = floor(vUv * blocks) / blocks;
    vec2 localUv = fract(vUv * blocks) - vec2(0.5);
    
    vec4 blockColor = texture(inputTex, blockUv + (0.5 / blocks));
    float luma = dot(blockColor.rgb, vec3(0.299, 0.587, 0.114));
    
    // Forma de celda según luminosidad (más grande cuanto más claro)
    float radius = luma * 0.55;
    float dist = length(localUv);
    float mask = smoothstep(radius, radius - 0.08, dist);
    
    vec3 result = blockColor.rgb * mask * pc.contrast;
    outColor = vec4(clamp(result, 0.0, 1.0), blockColor.a);
}
