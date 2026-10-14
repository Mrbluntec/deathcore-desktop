#version 450
// ESCRITORIO · Mate de seguimiento (track matte de After Effects). La capa y su
// mate ya vienen compuestos EN EL LIENZO, cada uno con su transformación; aquí
// solo se multiplica la capa por el alfa o la luminancia del mate.
// mode: 1 alfa · 2 alfa invertido · 3 luminancia · 4 luminancia invertida.
layout(set = 0, binding = 0) uniform sampler2D inputTex;   // la capa (premultiplicada)
layout(set = 0, binding = 1) uniform sampler2D maskTex;    // el mate (premultiplicado)
layout(push_constant) uniform Params { float mode; } pc;
layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 outColor;
void main() {
    vec4 c = texture(inputTex, vUv);
    vec4 m = texture(maskTex, vUv);
    int mode = int(pc.mode + 0.5);
    float a = (mode == 1 || mode == 2) ? m.a : dot(m.rgb, vec3(0.2126, 0.7152, 0.0722));
    if (mode == 2 || mode == 4) a = 1.0 - a;
    outColor = c * clamp(a, 0.0, 1.0);
}
