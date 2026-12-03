#version 450
// Deep Glow 2 multi-stage shader (prefilter, Jimenez downsample, tent upsample, physical composite).
// Todo entra y sale en RGBA premultiplicado (convención del compositor de Deathcore).
layout(set = 0, binding = 0) uniform sampler2D uTex;
layout(set = 0, binding = 1) uniform sampler2D uAux;

layout(push_constant) uniform Push {
    vec2 texelSize;
    vec2 filterRadius;
    float threshold;
    float thresholdSmooth;
    float exposure;
    float levelWeight;
    float chromaticAb;
    float unmult;
    float tintR;
    float tintG;
    float tintB;
    int stage;   // 0=prefilter, 1=downsample, 2=upsample, 3=composite
    int hasAux;  // 1 si uAux contiene el nivel inferior en upsample
    int _pad0;
} pc;

layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 outColor;

float softThresholdGain(float luma, float th, float sm) {
    if (luma <= 0.0) return 0.0;
    float knee = max(sm * 0.5, 1e-4);
    float low = th - knee;
    float high = th + knee;
    if (luma <= low) return 0.0;
    if (luma >= high) {
        float rq = high - low;
        float softC = (rq * rq) / (4.0 * knee);
        float excess = max(luma - th, softC);
        return clamp(excess / max(luma, 1e-5), 0.0, 1.0);
    }
    float x = luma - low;
    float contrib = (x * x) / (4.0 * knee);
    return clamp(contrib / max(luma, 1e-5), 0.0, 1.0);
}

vec4 stagePrefilter() {
    vec2 d = pc.texelSize * 0.5;
    vec4 s0 = texture(uTex, vUv + vec2(-d.x, -d.y));
    vec4 s1 = texture(uTex, vUv + vec2( d.x, -d.y));
    vec4 s2 = texture(uTex, vUv + vec2(-d.x,  d.y));
    vec4 s3 = texture(uTex, vUv + vec2( d.x,  d.y));
    vec4 avg = 0.25 * (s0 + s1 + s2 + s3);

    float a = clamp(avg.a, 0.0, 1.0);
    vec3 straight = a > 1e-4 ? (avg.rgb / a) : vec3(0.0);
    float luma = dot(straight, vec3(0.2126, 0.7152, 0.0722));
    float gain = softThresholdGain(luma, pc.threshold, pc.thresholdSmooth);

    vec3 tint = vec3(pc.tintR, pc.tintG, pc.tintB);
    vec3 glowRgb = straight * tint * gain * a;
    float glowA = clamp(luma * gain * a, 0.0, 1.0);
    return vec4(glowRgb, glowA);
}

vec4 stageDownsample() {
    vec2 t = pc.texelSize;
    vec4 a = texture(uTex, vUv + vec2(-2.0, -2.0) * t);
    vec4 b = texture(uTex, vUv + vec2( 0.0, -2.0) * t);
    vec4 c = texture(uTex, vUv + vec2( 2.0, -2.0) * t);
    vec4 d = texture(uTex, vUv + vec2(-1.0, -1.0) * t);
    vec4 e = texture(uTex, vUv + vec2( 1.0, -1.0) * t);
    vec4 f = texture(uTex, vUv + vec2(-2.0,  0.0) * t);
    vec4 g = texture(uTex, vUv);
    vec4 h = texture(uTex, vUv + vec2( 2.0,  0.0) * t);
    vec4 i = texture(uTex, vUv + vec2(-1.0,  1.0) * t);
    vec4 j = texture(uTex, vUv + vec2( 1.0,  1.0) * t);
    vec4 k = texture(uTex, vUv + vec2(-2.0,  2.0) * t);
    vec4 l = texture(uTex, vUv + vec2( 0.0,  2.0) * t);
    vec4 m = texture(uTex, vUv + vec2( 2.0,  2.0) * t);

    vec4 acc = (d + e + i + j) * 0.125;
    acc += (a + b + g + f) * 0.03125;
    acc += (b + c + h + g) * 0.03125;
    acc += (f + g + l + k) * 0.03125;
    acc += (g + h + m + l) * 0.03125;
    return acc;
}

vec4 stageUpsample() {
    vec4 cur = texture(uTex, vUv) * pc.levelWeight;
    if (pc.hasAux == 0) {
        return cur;
    }
    vec2 d = pc.texelSize * pc.filterRadius;
    vec4 up = vec4(0.0);
    up += texture(uAux, vUv + vec2(-d.x, -d.y)) * (1.0 / 16.0);
    up += texture(uAux, vUv + vec2( 0.0, -d.y)) * (2.0 / 16.0);
    up += texture(uAux, vUv + vec2( d.x, -d.y)) * (1.0 / 16.0);
    up += texture(uAux, vUv + vec2(-d.x,  0.0)) * (2.0 / 16.0);
    up += texture(uAux, vUv)                    * (4.0 / 16.0);
    up += texture(uAux, vUv + vec2( d.x,  0.0)) * (2.0 / 16.0);
    up += texture(uAux, vUv + vec2(-d.x,  d.y)) * (1.0 / 16.0);
    up += texture(uAux, vUv + vec2( 0.0,  d.y)) * (2.0 / 16.0);
    up += texture(uAux, vUv + vec2( d.x,  d.y)) * (1.0 / 16.0);
    return cur + up;
}

vec4 sampleGlowChromatic(vec2 uv) {
    if (pc.chromaticAb <= 0.001) {
        return texture(uAux, uv);
    }
    vec2 dir = (uv - vec2(0.5)) * (pc.chromaticAb * 0.025);
    vec4 sr = texture(uAux, clamp(uv + dir, vec2(0.0), vec2(1.0)));
    vec4 sg = texture(uAux, uv);
    vec4 sb = texture(uAux, clamp(uv - dir, vec2(0.0), vec2(1.0)));
    return vec4(sr.r, sg.g, sb.b, max(max(sr.a, sg.a), sb.a));
}

vec4 stageComposite() {
    vec4 base = texture(uTex, vUv);
    vec4 g = sampleGlowChromatic(vUv);

    vec3 glowRgb = max(g.rgb, vec3(0.0)) * max(pc.exposure, 0.0);
    // Compresión suave en altas luces para evitar recortes bruscos en 8 bits.
    glowRgb = glowRgb / (vec3(1.0) + glowRgb * 0.25);
    float glowLuma = dot(glowRgb, vec3(0.2126, 0.7152, 0.0722));
    float glowA = clamp(max(g.a * pc.exposure * 0.5, glowLuma), 0.0, 1.0);

    vec3 compRgb = base.rgb + glowRgb * (vec3(1.0) - clamp(base.rgb, vec3(0.0), vec3(1.0)) * 0.35);
    float compA = clamp(max(base.a, glowA), 0.0, 1.0);

    float u = clamp(pc.unmult, 0.0, 1.0);
    vec3 outRgb = mix(compRgb, glowRgb, u);
    float outA = mix(compA, glowA, u);
    return vec4(outRgb, outA);
}

void main() {
    if (pc.stage == 0) outColor = stagePrefilter();
    else if (pc.stage == 1) outColor = stageDownsample();
    else if (pc.stage == 2) outColor = stageUpsample();
    else outColor = stageComposite();
}
