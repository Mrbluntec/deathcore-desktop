#version 450
// Bend It (porte de EffectCraft distort2.rs :: bend_it / CC Bend It).
//
// Dobla la capa en arco circular a lo largo de una columna entre Start y End,
// conservando la base estática previa al inicio y la continuación rígida tras
// el punto final. En abs(bend) < 1e-4 devuelve la imagen original intacta.
layout(set = 0, binding = 0) uniform sampler2D inputTex;
layout(push_constant) uniform Params {
    layout(offset = 0)  float bend;   // ángulo de curvatura en grados (-180..180)
    layout(offset = 4)  float startX; // ancla inicial X (0..1)
    layout(offset = 8)  float startY; // ancla inicial Y (0..1)
    layout(offset = 12) float endX;   // ancla final X (0..1)
    layout(offset = 16) float endY;   // ancla final Y (0..1)
} pc;
layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 outColor;

vec4 sampleAtSrc(vec2 s, vec2 a, vec2 n, vec2 aspectScale, float u, float w) {
    vec2 srcP = s + a * u + n * w;
    vec2 uv = srcP / aspectScale;
    if (uv.x < 0.0 || uv.x > 1.0 || uv.y < 0.0 || uv.y > 1.0) return vec4(0.0);
    return texture(inputTex, uv);
}

void main() {
    if (abs(pc.bend) < 1e-4) {
        outColor = texture(inputTex, vUv);
        return;
    }

    vec2 res = vec2(max(textureSize(inputTex, 0), ivec2(1)));
    vec2 aspectScale = vec2(res.x / res.y, 1.0);
    vec2 p = vUv * aspectScale;
    vec2 s = vec2(pc.startX, pc.startY) * aspectScale;
    vec2 e = vec2(pc.endX, pc.endY) * aspectScale;

    float L = length(e - s);
    if (L < 1e-4) {
        outColor = texture(inputTex, vUv);
        return;
    }

    float beta = radians(pc.bend);
    vec2 a = (e - s) / L;
    vec2 n = vec2(-a.y, a.x);
    if (beta < 0.0) {
        beta = -beta;
        n = -n;
    }
    beta = max(beta, 1e-5);

    float rho = L / beta;
    vec2 pe = vec2(rho * sin(beta), rho - rho * cos(beta));
    vec2 t = vec2(cos(beta), sin(beta));
    vec2 nn = vec2(-sin(beta), cos(beta));

    vec2 v = p - s;
    float lx = dot(v, a);
    float ly = dot(v, n);

    // 1) Arco de curvatura entre Start y End
    float dx = lx;
    float dy = ly - rho;
    float th = atan(dx, -dy);
    if (th >= 0.0 && th <= beta) {
        float u = rho * th;
        float w = rho - length(vec2(dx, dy));
        vec4 col = sampleAtSrc(s, a, n, aspectScale, u, w);
        if (col.a > 1e-4) {
            outColor = col;
            return;
        }
    }

    // 2) Continuación rígida pasada la punta End
    vec2 ev = vec2(lx, ly) - pe;
    float u2 = dot(ev, t);
    if (u2 >= 0.0) {
        float w2 = dot(ev, nn);
        vec4 col = sampleAtSrc(s, a, n, aspectScale, L + u2, w2);
        if (col.a > 1e-4) {
            outColor = col;
            return;
        }
    }

    // 3) Tramo estático previo a Start
    if (lx < 0.0) {
        vec4 col = sampleAtSrc(s, a, n, aspectScale, lx, ly);
        if (col.a > 1e-4) {
            outColor = col;
            return;
        }
    }

    outColor = vec4(0.0);
}
