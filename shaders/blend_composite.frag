#version 450
// ESCRITORIO · Modos de fusión avanzados por shader (Superponer, Luz fuerte,
// Luz suave, Sobreexponer, Subexponer, Diferencia, Exclusión) para GPUs sin
// VK_EXT_blend_operation_advanced (MoltenVK en Mac). La capa ya viene
// compuesta EN EL LIENZO con su transformación y opacidad; el fondo es todo lo
// que había debajo. Fórmulas W3C Compositing Level 1 sobre premultiplicado:
//   co = cs·(1−αb) + cb·(1−αs) + αs·αb·B(Cb, Cs)      αo = αs + αb·(1−αs)
// mode = BlendMode de clip.h: 6 Overlay · 7 HardLight · 8 SoftLight ·
//        9 ColorDodge · 10 ColorBurn · 11 Difference · 12 Exclusion
layout(set = 0, binding = 0) uniform sampler2D inputTex;   // capa (premultiplicada)
layout(set = 0, binding = 1) uniform sampler2D maskTex;    // fondo (premultiplicado)
layout(push_constant) uniform Params { float mode; } pc;
layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 outColor;

vec3 hardLight(vec3 b, vec3 s) {
    return mix(2.0 * b * s, 1.0 - 2.0 * (1.0 - b) * (1.0 - s), step(0.5, s));
}
vec3 softLight(vec3 b, vec3 s) {
    vec3 d = mix(sqrt(b), ((16.0 * b - 12.0) * b + 4.0) * b, step(b, vec3(0.25)));
    return mix(b + (2.0 * s - 1.0) * (d - b), b - (1.0 - 2.0 * s) * b * (1.0 - b), step(s, vec3(0.5)));
}
vec3 colorDodge(vec3 b, vec3 s) {
    vec3 r = min(vec3(1.0), b / max(1.0 - s, vec3(1e-5)));
    r = mix(r, vec3(1.0), step(1.0, s));
    return mix(r, vec3(0.0), step(b, vec3(0.0)));
}
vec3 colorBurn(vec3 b, vec3 s) {
    vec3 r = 1.0 - min(vec3(1.0), (1.0 - b) / max(s, vec3(1e-5)));
    r = mix(r, vec3(0.0), step(s, vec3(0.0)));
    return mix(r, vec3(1.0), step(1.0, b));
}

void main() {
    vec4 s = texture(inputTex, vUv);
    vec4 b = texture(maskTex, vUv);
    vec3 Cs = s.a > 1e-5 ? s.rgb / s.a : vec3(0.0);
    vec3 Cb = b.a > 1e-5 ? b.rgb / b.a : vec3(0.0);
    int m = int(pc.mode + 0.5);
    vec3 B;
    if (m == 6) B = hardLight(Cs, Cb);           // Overlay = HardLight con capas invertidas
    else if (m == 7) B = hardLight(Cb, Cs);
    else if (m == 8) B = softLight(Cb, Cs);
    else if (m == 9) B = colorDodge(Cb, Cs);
    else if (m == 10) B = colorBurn(Cb, Cs);
    else if (m == 11) B = abs(Cb - Cs);
    else if (m == 12) B = Cb + Cs - 2.0 * Cb * Cs;
    else B = Cs;
    B = clamp(B, 0.0, 1.0);
    vec3 co = s.rgb * (1.0 - b.a) + b.rgb * (1.0 - s.a) + s.a * b.a * B;
    float ao = s.a + b.a * (1.0 - s.a);
    outColor = vec4(co, ao);
}