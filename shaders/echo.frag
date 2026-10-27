#version 450
// Echo (After Effects Time › Echo) — combina el fotograma actual con hasta 8
// copias retardadas del historial (`neighbourTex`), atenuadas por `decay` y
// combinadas según el operador elegido:
//   0 · Add (suma estelas luminosas)
//   1 · Maximum (máximo por canal)
//   2 · Minimum (mínimo por canal)
//   3 · Screen (pantalla: 1 - (1-a)*(1-b))
//   4 · Composite in Back (las estelas detrás del alfa/luma actual)
//   5 · Composite in Front (las estelas delante del actual)
//   6 · Blend (media ponderada)
layout(set = 0, binding = 0) uniform sampler2D inputTex;     // fotograma actual
layout(set = 0, binding = 1) uniform sampler2D neighbourTex; // fotograma vecino / historial
layout(push_constant) uniform Params {
    layout(offset = 0)  float echoes;            // número de ecos (1..8)
    layout(offset = 4)  float decay;             // atenuación por eco (0..1)
    layout(offset = 8)  float startingIntensity; // intensidad inicial (0..2)
    layout(offset = 12) float operatorMode;      // 0..6
    layout(offset = 16) float offsetX;           // paso espacial X por eco en UV
    layout(offset = 20) float offsetY;           // paso espacial Y por eco en UV
} pc;
layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 outColor;

vec4 combineEcho(vec4 acc, vec4 s, int op, float bw) {
    vec4 b = clamp(s, 0.0, 1.0);
    if (op == 0) {
        return vec4(clamp(acc.rgb + b.rgb, 0.0, 1.0), max(acc.a, b.a));
    } else if (op == 1) {
        return max(acc, b);
    } else if (op == 2) {
        return min(acc, b);
    } else if (op == 3) {
        return vec4(1.0 - (1.0 - acc.rgb) * (1.0 - b.rgb), max(acc.a, b.a));
    } else if (op == 4) {
        float w = clamp(dot(acc.rgb, vec3(0.299, 0.587, 0.114)), 0.0, 1.0);
        return vec4(clamp(acc.rgb + (1.0 - w) * b.rgb, 0.0, 1.0), max(acc.a, b.a));
    } else if (op == 5) {
        float w = clamp(dot(b.rgb, vec3(0.299, 0.587, 0.114)), 0.0, 1.0);
        return vec4(clamp(b.rgb + (1.0 - w) * acc.rgb, 0.0, 1.0), max(acc.a, b.a));
    } else {
        return mix(acc, b, bw);
    }
}

void main() {
    vec4 cur = texture(inputTex, vUv);
    int count = clamp(int(round(pc.echoes)), 1, 8);
    int op = clamp(int(round(pc.operatorMode)), 0, 6);
    float d = clamp(pc.decay, 0.0, 1.0);
    float w = max(0.0, pc.startingIntensity);

    vec4 acc = vec4(clamp(cur.rgb * w, 0.0, 1.0), cur.a);
    float totalW = max(1e-4, w);
    vec2 stepUv = vec2(pc.offsetX, pc.offsetY);

    for (int i = 1; i <= count; ++i) {
        w *= d;
        vec2 uv = clamp(vUv - stepUv * float(i), vec2(0.0), vec2(1.0));
        // Mezcla progresiva del fotograma actual desplazado y el del historial
        float hMix = clamp(float(i) / float(count), 0.25, 1.0);
        vec4 sA = texture(inputTex, uv);
        vec4 sB = texture(neighbourTex, uv);
        vec4 s = mix(sA, sB, hMix);
        s.rgb *= w;
        totalW += w;
        float bw = w / totalW;
        acc = combineEcho(acc, s, op, bw);
    }
    outColor = clamp(acc, 0.0, 1.0);
}
