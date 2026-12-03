#version 450
// Sable de luz (Saber de VideoCopilot) — el nodo de Vulkan.
//
// QUÉ HACE:
//   Convierte un TRAZO (la tinta de la capa: el trazo de una forma, una línea)
//   en una hoja de luz con filo: la tinta se engorda (la hoja), aparece un
//   núcleo blanco y caliente, y el resto se tiñe con el color del calor; al
//  rededor, un resplandor.
//
// TRES PASADAS (el mismo patrón que Deep Glow 2: el efecto tiene sus propias
// texturas intermedias):
//   0 · la dilatación HORIZONTAL del alfa del trazo  -> scratchH
//   1 · la dilatación VERTICAL (la hoja)               -> scratchBeam
//   2 · el compuesto: la hoja + el núcleo + el calor + el resplandor
//
// POR QUÉ DILATAR Y NO DESBLUREAR:
//   El núcleo de caja submuestreado del original (RE: ApplySubsampledBoxBlurKernel)
//   sirve para el RESPLANDOR: un trazo fino difuminado con una caja da una
//   meseta plana, no un halo. La hoja, en cambio, es el trazo DESPLAZADO: en
//   el mundo vectorial eso es "DrawRoundCorner" sobre la polilínea, y en raster
//   es el máximo de la ventana (la dilatación). El máximo separable da la
//   misma figura que el desplazamiento, y su geometría es exacta.
//
// LA ARITMÉTICA:
//   Es la del núcleo (core/effects/saber.h), que es su REFERENCIA: aquí está
//   traducida literalmente. Si se toca una fórmula, se toca en los dos sitios.

layout(set = 0, binding = 0) uniform sampler2D srcTex;    // la capa (o el scratch)
layout(set = 0, binding = 1) uniform sampler2D dilateTex; // la dilatación horizontal
layout(set = 0, binding = 2) uniform sampler2D beamTex;   // la hoja

layout(push_constant) uniform Push {
    layout(offset = 0)  vec2  texel;        // 1 / tamaño del lienzo
    layout(offset = 8)  float horizRadius;  // el radio de la dilatación horizontal
    layout(offset = 12) float vertRadius;   // el radio de la vertical (la hoja)
    layout(offset = 16) float glowRadius;   // el radio del resplandor, px
    layout(offset = 20) float mixAmount;    // cuánto se mezcla con el original
    layout(offset = 24) float mixGlow;      // cuánto brilla el resplandor
    layout(offset = 28) float intensity;    // la intensidad
    layout(offset = 32) float softness;     // el difuminado del borde de la hoja
    layout(offset = 36) float direction;    // la dirección del filo (-1..1)
    layout(offset = 40) float heatAmount;   // el calor
    layout(offset = 44) float heatDirection;
    layout(offset = 48) float heatCenter;
    layout(offset = 52) float heatSpread;
    layout(offset = 56) int   stage;        // 0 horizontal · 1 vertical · 2 compuesto
} pc;

layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 outColor;

// El tope de la ventana de máximo: la hoja máxima son 32 px de radio, así que
// 65 muestras (2·32+1) bastan de sobra.
const int kMaxWindow = 65;

// El máximo de la ventana en un eje: la dilatación (el trazo engordado).
float maxWindow(sampler2D tex, vec2 uv, vec2 texel, float radius, int axis) {
    int taps = int(2.0 * radius) + 1;
    float best = 0.0;
    for (int i = 0; i < kMaxWindow; ++i) {
        if (i >= taps) break;
        float off = -radius + float(i);   // los desplazamientos son enteros
        vec2 d = (axis == 0) ? vec2(off * texel.x, 0.0) : vec2(0.0, off * texel.y);
        best = max(best, texture(tex, uv + d).r);
    }
    return best;
}

// El difuminado del borde: una caja densa de nueve muestras.
float softMask(sampler2D tex, vec2 uv, vec2 texel, float spread) {
    float acc = 0.0;
    for (int i = 0; i < 9; ++i) {
        float off = (float(i) - 4.0) * spread;
        acc += texture(tex, uv + vec2(off * texel.x, 0.0)).r;
    }
    return acc / 9.0;
}

// La curva de calor (núcleo: saberHeatColor). Cuatro paradas: rojo profundo →
// rojo vivo → naranja → blanco.
vec3 saberHeatColor(float t) {
    float v = clamp(t, 0.0, 1.0);
    vec3 c0 = vec3(0.22, 0.02, 0.00);
    vec3 c1 = vec3(0.95, 0.16, 0.02);
    vec3 c2 = vec3(1.00, 0.62, 0.10);
    vec3 c3 = vec3(1.00, 0.96, 0.78);
    vec3 col;
    if (v <= 0.35) {
        col = mix(c0, c1, v / 0.35);
    } else if (v <= 0.70) {
        col = mix(c1, c2, (v - 0.35) / 0.35);
    } else {
        col = mix(c2, c3, (v - 0.70) / 0.30);
    }
    return col;
}

void main() {
    if (pc.stage == 0) {
        // La dilatación horizontal de la tinta del trazo.
        int taps = int(2.0 * pc.horizRadius) + 1;
        float best = 0.0;
        for (int i = 0; i < kMaxWindow; ++i) {
            if (i >= taps) break;
            float off = -pc.horizRadius + float(i);
            best = max(best, texture(srcTex, vUv + vec2(off * pc.texel.x, 0.0)).a);
        }
        outColor = vec4(best, best, best, 1.0);
        return;
    }
    if (pc.stage == 1) {
        // La dilatación vertical: la hoja (el trazo engordado).
        int taps = int(2.0 * pc.vertRadius) + 1;
        float best = 0.0;
        for (int i = 0; i < kMaxWindow; ++i) {
            if (i >= taps) break;
            float off = -pc.vertRadius + float(i);
            best = max(best, texture(srcTex, vUv + vec2(0.0, off * pc.texel.y)).r);
        }
        outColor = vec4(best, best, best, 1.0);
        return;
    }

    // ── El compuesto ────────────────────────────────────────────────────────
    vec4 orig = texture(srcTex, vUv);
    float a = orig.a;

    // La hoja y su borde difuminado (el "softness").
    float beamSoft = clamp(softMask(beamTex, vUv, pc.texel, 1.0 + 2.0 * pc.softness), 0.0, 1.0);

    // El núcleo: el máximo vertical de la dilatación horizontal, con la
    // ventana del núcleo (el "center" decide su radio).
    float core = maxWindow(dilateTex, vUv, pc.texel, pc.horizRadius, 1);

    // El lado del punto: el gradiente de la tinta apunta hacia fuera del
    // trazo, así que su producto con la dirección pedida dice de qué lado
    // está el píxel.
    float aL = texture(srcTex, vUv - vec2(pc.texel.x, 0.0)).a;
    float aR = texture(srcTex, vUv + vec2(pc.texel.x, 0.0)).a;
    float aU = texture(srcTex, vUv - vec2(0.0, pc.texel.y)).a;
    float aD = texture(srcTex, vUv + vec2(0.0, pc.texel.y)).a;
    vec2 grad = vec2(aR - aL, aD - aU);
    vec2 n = grad / max(length(grad), 1e-4);
    float angBlade = pc.direction * 1.5707963;
    float angHeat = pc.heatDirection * 1.5707963;
    float bladeSide = dot(n, vec2(cos(angBlade), sin(angBlade)));
    float heatSide = dot(n, vec2(cos(angHeat), sin(angHeat)));

    // El perfil (núcleo: saberBladeProfile). Aquí la hoja llega YA difuminada
    // (`beamSoft`): el difuminado del borde es lo que da a la banda de calor su
    // transición en vez de un escalón.
    float tilt = 0.75 + 0.25 * (0.5 + 0.5 * clamp(bladeSide, -1.0, 1.0));
    float blade = max(beamSoft * tilt, core);
    float pos = clamp(pc.heatCenter, 0.0, 1.0);
    float width = (0.04 + 0.46 * clamp(pc.heatSpread, 0.0, 1.0)) * (1.0 + 0.5 * pc.softness);
    float d = abs(beamSoft - pos) / width;
    float band = 1.0 - smoothstep(0.0, 1.0, d);
    float sideHeat = 0.35 + 0.65 * (0.5 + 0.5 * clamp(heatSide, -1.0, 1.0));
    float amount = clamp(pc.heatAmount, 0.0, 1.0);
    float heat = 1.0 + (band * sideHeat - 1.0) * amount;

    // El color: el núcleo es blanco; el resto, el color del calor.
    vec3 heatCol = saberHeatColor(heat);
    vec3 bladeCol = mix(heatCol, vec3(1.0, 0.97, 0.90), clamp(core, 0.0, 1.0)) * pc.intensity;

    float m = clamp(pc.mixAmount, 0.0, 1.0);
    vec3 col = mix(orig.rgb, bladeCol * blade, m);

    // El resplandor: el halo de la hoja (una espiral de dieciséis muestras).
    const float PHI = 2.39996;
    const int GLOW_TAPS = 16;
    float glow = 0.0;
    for (int i = 0; i < GLOW_TAPS; ++i) {
        float rr = sqrt(float(i + 1) / float(GLOW_TAPS));
        float th = float(i) * PHI;
        vec2 off = vec2(cos(th), sin(th)) * rr * pc.glowRadius * pc.texel;
        glow += texture(beamTex, vUv + off).r;
    }
    glow /= float(GLOW_TAPS);

    float glowAmt = clamp(glow * clamp(pc.mixGlow, 0.0, 1.0), 0.0, 1.0) * pc.intensity;
    vec3 outRGB = col + heatCol * glowAmt * 0.6;
    float outA = clamp(max(max(a, blade * m), glowAmt), 0.0, 1.0);
    outColor = vec4(clamp(outRGB, 0.0, 1.0), outA);
}
