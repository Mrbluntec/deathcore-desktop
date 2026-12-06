#version 450
// Bevel Alpha (estilo After Effects): crea un bisel 3D iluminado sobre los
// bordes del canal alfa de cualquier texto, logo o forma.
layout(set = 0, binding = 0) uniform sampler2D inputTex;
layout(push_constant) uniform Params {
    layout(offset = 0)  float thickness;  // grosor del bisel (0.002..0.04)
    layout(offset = 4)  float angleDeg;   // ángulo de luz (-180..180)
    layout(offset = 8)  float intensity;  // fuerza del bisel (0..2.0)
    layout(offset = 12) float softness;   // suavizado del gradiente (0.5..3.0)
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
    vec2 d = vec2(max(0.001, pc.thickness)) * (minDim / res);
    vec2 pad = 0.5 / res;

    // Sobel 3x3 sobre el canal alfa para normales suaves del bisel
    float tl = texture(inputTex, clamp(vUv + vec2(-d.x, -d.y), pad, 1.0 - pad)).a;
    float t  = texture(inputTex, clamp(vUv + vec2( 0.0, -d.y), pad, 1.0 - pad)).a;
    float tr = texture(inputTex, clamp(vUv + vec2( d.x, -d.y), pad, 1.0 - pad)).a;
    float l  = texture(inputTex, clamp(vUv + vec2(-d.x,  0.0), pad, 1.0 - pad)).a;
    float r  = texture(inputTex, clamp(vUv + vec2( d.x,  0.0), pad, 1.0 - pad)).a;
    float bl = texture(inputTex, clamp(vUv + vec2(-d.x,  d.y), pad, 1.0 - pad)).a;
    float b  = texture(inputTex, clamp(vUv + vec2( 0.0,  d.y), pad, 1.0 - pad)).a;
    float br = texture(inputTex, clamp(vUv + vec2( d.x,  d.y), pad, 1.0 - pad)).a;

    float gx = (tr + 2.0 * r + br) - (tl + 2.0 * l + bl);
    float gy = (bl + 2.0 * b + br) - (tl + 2.0 * t + tr);
    vec2 grad = vec2(gx, gy) / max(0.5, pc.softness);

    float rad = radians(pc.angleDeg);
    vec2 lightDir = vec2(cos(rad), sin(rad));
    float bevel = dot(grad, lightDir) * max(0.0, pc.intensity);

    vec3 highlight = vec3(1.0) * max(0.0, bevel) * 0.65 * src.a;
    vec3 shadow = src.rgb * (1.0 - clamp(-bevel * 0.55, 0.0, 0.75));
    vec3 rgb = clamp(shadow + highlight, vec3(0.0), vec3(4.0));
    outColor = vec4(rgb, src.a);
}
