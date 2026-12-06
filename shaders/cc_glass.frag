#version 450
// CC Glass (After Effects CycoreFX): refracción y relieve especular 3D sobre
// luminancia/alfa para acabado vidrio líquido / cromo.
layout(set = 0, binding = 0) uniform sampler2D inputTex;
layout(push_constant) uniform Params {
    layout(offset = 0)  float bumpHeight;    // altura de relieve (0..3.0)
    layout(offset = 4)  float softness;      // radio de suavizado (0.002..0.04)
    layout(offset = 8)  float displacement;  // refracción UV (0..0.15)
    layout(offset = 12) float lightAngle;    // ángulo de luz en grados (-180..180)
    layout(offset = 16) float specular;      // brillo especular (0..2.5)
} pc;
layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 outColor;

float heightAt(vec2 uv) {
    vec4 s = texture(inputTex, clamp(uv, vec2(0.0), vec2(1.0)));
    float luma = dot(s.rgb, vec3(0.299, 0.587, 0.114));
    return (luma * 0.7 + s.a * 0.3);
}

void main() {
    vec4 base = texture(inputTex, vUv);
    vec2 res = vec2(max(textureSize(inputTex, 0), ivec2(1)));
    float minDim = min(res.x, res.y);
    vec2 d = vec2(max(0.001, pc.softness)) * (minDim / res);

    float hx0 = heightAt(vUv - vec2(d.x, 0.0));
    float hx1 = heightAt(vUv + vec2(d.x, 0.0));
    float hy0 = heightAt(vUv - vec2(0.0, d.y));
    float hy1 = heightAt(vUv + vec2(0.0, d.y));

    vec2 grad = vec2(hx0 - hx1, hy0 - hy1) * max(0.0, pc.bumpHeight);
    vec2 refrUv = clamp(vUv + grad * pc.displacement, vec2(0.0), vec2(1.0));
    vec4 refr = texture(inputTex, refrUv);

    vec3 N = normalize(vec3(grad.x * 2.5, grad.y * 2.5, 1.0));
    float rad = radians(pc.lightAngle);
    vec3 L = normalize(vec3(cos(rad), sin(rad), 0.75));
    vec3 V = vec3(0.0, 0.0, 1.0);
    vec3 H = normalize(L + V);

    float diff = max(0.0, dot(N, L)) * 0.25;
    float spec = pow(max(0.0, dot(N, H)), 28.0) * max(0.0, pc.specular);
    float rim = pow(1.0 - max(0.0, N.z), 2.0) * 0.35 * max(0.0, pc.specular);

    vec3 rgb = refr.rgb * (0.85 + diff) + vec3(spec + rim) * refr.a;
    outColor = vec4(clamp(rgb, vec3(0.0), vec3(4.0)), refr.a);
}
