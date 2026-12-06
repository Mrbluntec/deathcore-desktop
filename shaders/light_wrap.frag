#version 450
// Light Wrap (estilo After Effects / Nuke): desborda luz ambiental alrededor
// de los bordes del canal alfa para integrar logos, textos o cromas en la escena.
layout(set = 0, binding = 0) uniform sampler2D inputTex;
layout(push_constant) uniform Params {
    layout(offset = 0)  float radius;     // radio de envoltura (0.005..0.08)
    layout(offset = 4)  float intensity;  // intensidad de la luz (0..2.5)
    layout(offset = 8)  float softness;   // suavizado de borde (0.2..2.0)
    layout(offset = 12) float colorR;     // tinte de luz R (0..1)
    layout(offset = 16) float colorG;     // tinte de luz G (0..1)
    layout(offset = 20) float colorB;     // tinte de luz B (0..1)
} pc;
layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 outColor;

void main() {
    vec4 src = texture(inputTex, vUv);
    if (src.a <= 1e-4) {
        outColor = src;
        return;
    }
    vec2 res = vec2(max(textureSize(inputTex, 0), ivec2(1)));
    float minDim = min(res.x, res.y);
    vec2 stepUv = vec2(max(0.002, pc.radius)) * (minDim / res);
    vec2 pad = 0.5 / res;

    // Muestreo en dos anillos (16 puntos) del inverso del alfa para hallar
    // cuánto "exterior" rodea a este píxel interior.
    float outside = 0.0;
    const int N = 12;
    for (int i = 0; i < N; ++i) {
        float ang = 6.2831853 * float(i) / float(N);
        vec2 dir = vec2(cos(ang), sin(ang));
        float a1 = texture(inputTex, clamp(vUv + dir * stepUv * 0.5, pad, 1.0 - pad)).a;
        float a2 = texture(inputTex, clamp(vUv + dir * stepUv, pad, 1.0 - pad)).a;
        outside += (1.0 - a1) * 0.65 + (1.0 - a2) * 0.35;
    }
    outside = clamp(outside / float(N), 0.0, 1.0);
    float wrap = pow(outside, max(0.25, pc.softness)) * max(0.0, pc.intensity);
    vec3 tint = vec3(pc.colorR, pc.colorG, pc.colorB);
    // Screen-like lift premultiplicado por src.a
    vec3 wrapped = src.rgb + (vec3(src.a) - src.rgb) * clamp(wrap, 0.0, 1.0) * tint + tint * max(0.0, wrap - 1.0) * 0.4 * src.a;
    outColor = vec4(clamp(wrapped, vec3(0.0), vec3(4.0)), src.a);
}
