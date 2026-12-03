#version 450
// Light Sweep (porte de EffectCraft generate2.rs :: light_sweep / CC Light Sweep).
//
// Proyecta un haz de luz direccional animable (centro + ángulo + ancho) con
// realce especular sobre los bordes alfa de la capa (ideal para logos, textos
// y gráficos en movimiento). Salida en espacio premultiplicado.
layout(set = 0, binding = 0) uniform sampler2D inputTex;
layout(push_constant) uniform Params {
    layout(offset = 0)  float centerX;       // posición X del haz (0..1)
    layout(offset = 4)  float centerY;       // posición Y del haz (0..1)
    layout(offset = 8)  float angleDeg;      // ángulo en grados (-180..180)
    layout(offset = 12) float width;         // ancho del haz normalizado (0.01..0.6)
    layout(offset = 16) float intensity;     // intensidad del haz (0..3)
    layout(offset = 20) float edgeIntensity; // brillo sobre bordes alfa (0..2.5)
    layout(offset = 24) float edgeThickness; // radio de muestreo de borde (0.002..0.08)
    layout(offset = 28) float colorR;        // componente rojo de la luz (0..1)
    layout(offset = 32) float colorG;        // componente verde de la luz (0..1)
    layout(offset = 36) float colorB;        // componente azul de la luz (0..1)
} pc;
layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 outColor;

void main() {
    vec4 src = texture(inputTex, vUv);
    vec2 res = vec2(max(textureSize(inputTex, 0), ivec2(1)));
    float minDim = min(res.x, res.y);
    vec2 aspect = res / minDim;

    float rad = radians(pc.angleDeg);
    vec2 n = vec2(cos(rad), sin(rad));
    vec2 delta = (vUv - vec2(pc.centerX, pc.centerY)) * aspect;
    float d = abs(dot(delta, n));

    float halfW = max(0.005, pc.width * 0.5);
    float nd = d / halfW;
    float beam = exp(-nd * nd * 2.5) * smoothstep(1.6, 0.25, nd);
    if (beam <= 1e-4) {
        outColor = src;
        return;
    }

    vec2 eStep = vec2(max(0.002, pc.edgeThickness)) * (minDim / res);
    vec2 pad = 0.5 / res;
    float ax1 = texture(inputTex, clamp(vUv + vec2(eStep.x, 0.0), pad, 1.0 - pad)).a;
    float ax0 = texture(inputTex, clamp(vUv - vec2(eStep.x, 0.0), pad, 1.0 - pad)).a;
    float ay1 = texture(inputTex, clamp(vUv + vec2(0.0, eStep.y), pad, 1.0 - pad)).a;
    float ay0 = texture(inputTex, clamp(vUv - vec2(0.0, eStep.y), pad, 1.0 - pad)).a;
    float edge = clamp(length(vec2(ax1 - ax0, ay1 - ay0)) * 2.0, 0.0, 1.0);

    vec3 lightRgb = vec3(pc.colorR, pc.colorG, pc.colorB);
    float lightAmt = beam * max(0.0, pc.intensity) + beam * edge * max(0.0, pc.edgeIntensity);
    vec3 rgb = clamp(src.rgb + lightRgb * lightAmt * src.a, vec3(0.0), vec3(4.0));
    outColor = vec4(rgb, src.a);
}
