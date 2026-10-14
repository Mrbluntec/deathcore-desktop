#version 450
// Pase FINAL del export (solo encoder surface): COPIA PURA.
//
// HISTORIAL DE CALIBRACIÓN (PHY110, medido con screenshots + frames):
//   · copy puro + dataspace SRGB full (0x20101): brillo medio 108 vs 106 del
//     original — el estado más cercano al color real.
//   · full→limited en shader (0-255 → 16-235) + BT.709 limited: SALIÓ MUCHO
//     MÁS BLANCO — el contenido del renderer NO está en full-range como se
//     asumió; el mapeo especulativo empeoró el color.
//   · CONCLUSIÓN: cualquier transformación de rango/gamma aquí es especulativa
//     y diverge del preview. El preview (UNORM + SurfaceFlinger) es la
//     referencia correcta; este pase debe ser NEUTRO. El ajuste fino se hará
//     comparando frames 1:1 del original vs el export, no a ciegas.
layout(set = 0, binding = 0) uniform sampler2D inputTex;
layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 outColor;

void main() {
    outColor = texture(inputTex, vUv);
}
