#version 450
// Corner Pin (estilo After Effects CC Power Pin): mapea el lienzo a un
// cuadrilátero arbitrario definido por las 4 esquinas normalizadas (0..1).
layout(set = 0, binding = 0) uniform sampler2D inputTex;
layout(push_constant) uniform Params {
    layout(offset = 0)  float tlX;
    layout(offset = 4)  float tlY;
    layout(offset = 8)  float trX;
    layout(offset = 12) float trY;
    layout(offset = 16) float blX;
    layout(offset = 20) float blY;
    layout(offset = 24) float brX;
    layout(offset = 28) float brY;
} pc;
layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 outColor;

float cross2(vec2 a, vec2 b) { return a.x * b.y - a.y * b.x; }

// Inversión exacta de interpolación bilineal: p = (1-v)((1-u)a + u*b) + v((1-u)d + u*c)
vec2 invBilinear(vec2 p, vec2 a, vec2 b, vec2 c, vec2 d) {
    vec2 e = b - a;
    vec2 f = d - a;
    vec2 g = a - b + c - d;
    vec2 h = p - a;

    float k2 = cross2(g, f);
    float k1 = cross2(e, f) + cross2(h, g);
    float k0 = cross2(h, e);

    if (abs(k2) < 1e-5) {
        float v = abs(k1) > 1e-6 ? -k0 / k1 : -1.0;
        vec2 denom = e + g * v;
        float u = abs(denom.x) > abs(denom.y)
            ? (h.x - f.x * v) / (abs(denom.x) > 1e-6 ? denom.x : 1.0)
            : (h.y - f.y * v) / (abs(denom.y) > 1e-6 ? denom.y : 1.0);
        return vec2(u, v);
    }
    float disc = k1 * k1 - 4.0 * k0 * k2;
    if (disc < 0.0) return vec2(-1.0);
    float sd = sqrt(disc);
    float v1 = (-k1 - sd) / (2.0 * k2);
    float v2 = (-k1 + sd) / (2.0 * k2);
    float v = (v1 >= -0.02 && v1 <= 1.02) ? v1 : v2;
    vec2 denom = e + g * v;
    float u = abs(denom.x) > abs(denom.y)
        ? (h.x - f.x * v) / (abs(denom.x) > 1e-6 ? denom.x : 1.0)
        : (h.y - f.y * v) / (abs(denom.y) > 1e-6 ? denom.y : 1.0);
    return vec2(u, v);
}

void main() {
    vec2 a = vec2(pc.tlX, pc.tlY);
    vec2 b = vec2(pc.trX, pc.trY);
    vec2 c = vec2(pc.brX, pc.brY);
    vec2 d = vec2(pc.blX, pc.blY);
    vec2 uv = invBilinear(vUv, a, b, c, d);
    if (uv.x < 0.0 || uv.x > 1.0 || uv.y < 0.0 || uv.y > 1.0) {
        outColor = vec4(0.0);
        return;
    }
    // Anti-aliasing suave en los bordes del cuadrilátero
    float edge = smoothstep(0.0, 0.004, uv.x) * smoothstep(0.0, 0.004, 1.0 - uv.x)
               * smoothstep(0.0, 0.004, uv.y) * smoothstep(0.0, 0.004, 1.0 - uv.y);
    vec4 col = texture(inputTex, uv);
    outColor = col * edge;
}
