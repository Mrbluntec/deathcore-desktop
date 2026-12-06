#version 450

layout(location = 0) in vec3 vWorldPos;
layout(location = 1) in vec3 vWorldNormal;
layout(location = 2) in vec2 vUv;
layout(location = 3) in vec4 vShadowClip;

struct LightGpu {
    vec4 posType;      // xyz = pos, w = type (0=Point,1=Spot,2=Directional,3=Ambient)
    vec4 poiIntensity; // xyz = poi, w = intensity
    vec4 colorSpec;    // rgb = color, w = specular
    vec4 params;       // x = ambient, y = shininess, z = cosOuter, w = cosInner
    vec4 extra;        // x = fillIntensity, y = shadowDarkness, z = castsShadows, w = unused
};

layout(std140, set = 0, binding = 0) uniform SceneUBO {
    mat4 viewProj;
    mat4 shadowViewProj;
    vec4 camPosAndCount; // xyz = camPos, w = float(lightCount)
    vec4 shadowInfo;     // x = active (0/1), y = darkness, z = texelSize, w = bias
    vec4 depthMap;       // x = customDepth (0/1), y = alpha, z = beta, w = 0
    LightGpu lights[8];
} uScene;

layout(set = 0, binding = 1) uniform sampler2D uAlbedoTex;
layout(set = 0, binding = 2) uniform sampler2D uShadowTex;

layout(push_constant) uniform DrawPush {
    mat4 world;
    vec4 baseTint;  // rgb = material baseColor * tint, a = material alpha
    vec4 pbrParams; // x = metallic, y = roughness, z = rimIntensity, w = acceptLights (0/1)
    vec4 modeFlags; // x = wireframe (0/1), yzw = wireColor
} uDraw;

layout(location = 0) out vec4 outColor;

float sampleShadowPCF(vec4 shadowClip, vec3 N, vec3 L) {
    if (uScene.shadowInfo.x < 0.5) return 1.0;
    vec3 ndc = shadowClip.xyz / max(abs(shadowClip.w), 1e-5);
    vec2 uv = ndc.xy * 0.5 + 0.5;
    float texel = uScene.shadowInfo.z;
    if (uv.x <= texel || uv.x >= 1.0 - texel ||
        uv.y <= texel || uv.y >= 1.0 - texel ||
        ndc.z <= 0.0 || ndc.z >= 1.0) {
        return 1.0;
    }

    float baseBias = uScene.shadowInfo.w;
    float bias = baseBias + 0.002 * (1.0 - max(dot(N, L), 0.0));
    float darkness = uScene.shadowInfo.y;
    float lit = 0.0;
    for (int dy = -1; dy <= 1; ++dy) {
        for (int dx = -1; dx <= 1; ++dx) {
            float d = texture(uShadowTex, uv + vec2(float(dx), float(dy)) * texel).r;
            if ((ndc.z - bias) <= d) lit += 1.0;
        }
    }
    float vis = lit / 9.0;
    return 1.0 - darkness * (1.0 - vis);
}

void main() {
    if (uDraw.modeFlags.x > 0.5) {
        float a = 0.92;
        outColor = vec4(uDraw.modeFlags.yzw * a, a);
        return;
    }

    vec4 texel = texture(uAlbedoTex, fract(vUv));
    vec3 albedo = uDraw.baseTint.rgb * texel.rgb;
    float alpha = clamp(uDraw.baseTint.a * texel.a, 0.0, 1.0);
    if (alpha < 0.01) discard;

    vec3 outRgb;
    if (uDraw.pbrParams.w < 0.5) {
        outRgb = albedo;
    } else {
        vec3 toCam = uScene.camPosAndCount.xyz - vWorldPos;
        float vLen = length(toCam);
        vec3 V = (vLen > 1e-5) ? (toCam / vLen) : vec3(0.0, 0.0, -1.0);

        vec3 N = normalize(vWorldNormal);
        if (dot(N, V) < 0.0) N = -N;

        float metallic = clamp(uDraw.pbrParams.x, 0.0, 1.0);
        float roughness = clamp(uDraw.pbrParams.y, 0.06, 0.98);
        float rimInt = max(0.0, uDraw.pbrParams.z);
        float shininess = max(4.0, (1.0 - roughness) * (1.0 - roughness) * 160.0);
        float specBase = 0.25 + 0.75 * (1.0 - roughness);

        int lightCount = clamp(int(uScene.camPosAndCount.w + 0.5), 0, 8);
        vec3 primaryL = vec3(0.0, 1.0, 0.0);
        if (lightCount > 0) {
            int t0 = int(uScene.lights[0].posType.w + 0.5);
            vec3 d0 = (t0 == 2) ? uScene.lights[0].posType.xyz
                                : (uScene.lights[0].posType.xyz - vWorldPos);
            float l0 = length(d0);
            if (l0 > 1e-5) primaryL = d0 / l0;
        }
        float shadowFactor = sampleShadowPCF(vShadowClip, N, primaryL);

        float ambSum = 0.0;
        vec3 diffSum = vec3(0.0);
        vec3 specSum = vec3(0.0);

        for (int li = 0; li < lightCount; ++li) {
            LightGpu L = uScene.lights[li];
            int ltype = int(L.posType.w + 0.5);
            float intensity = L.poiIntensity.w;
            vec3 lcolor = L.colorSpec.rgb;
            float lspec = L.colorSpec.w;
            float lambient = L.params.x;
            float lshininess = L.params.y;
            float cosOuter = L.params.z;
            float cosInner = L.params.w;
            float fillInt = L.extra.x;

            ambSum = max(ambSum, lambient);
            if (ltype == 3) {
                diffSum += lcolor * intensity * 0.65;
                continue;
            }

            vec3 rawDir = (ltype == 2) ? L.posType.xyz : (L.posType.xyz - vWorldPos);
            float dLen = length(rawDir);
            vec3 ldir = (dLen > 1e-5) ? (rawDir / dLen) : vec3(0.0, 0.0, -1.0);

            float atten = 1.0;
            if (ltype == 1) {
                vec3 aimRaw = L.poiIntensity.xyz - L.posType.xyz;
                float aLen = length(aimRaw);
                vec3 aim = (aLen > 1e-5) ? (aimRaw / aLen) : vec3(0.0, 0.0, 1.0);
                float cosAng = clamp(dot(-ldir, aim), -1.0, 1.0);
                float u = clamp((cosAng - cosOuter) / max(1e-4, cosInner - cosOuter), 0.0, 1.0);
                atten = u * u * (3.0 - 2.0 * u);
            }

            float sh = (li == 0) ? shadowFactor : 1.0;
            float ndl = max(0.0, dot(N, ldir)) * intensity * atten * sh;
            diffSum += lcolor * ndl;

            if (ndl > 0.0 && lspec > 0.0) {
                vec3 hRaw = ldir + V;
                float hLen = length(hRaw);
                vec3 H = (hLen > 1e-5) ? (hRaw / hLen) : V;
                float sp = pow(max(0.0, dot(N, H)), min(shininess, lshininess))
                         * specBase * lspec * intensity * atten * sh;
                specSum += lcolor * sp;
            }

            if (fillInt > 1e-3) {
                vec3 fPos = vec3(-L.posType.x, -L.posType.y * 0.4, L.posType.z);
                vec3 fRaw = fPos - vWorldPos;
                float fLen = length(fRaw);
                vec3 fdir = (fLen > 1e-5) ? (fRaw / fLen) : vec3(-0.65, 0.25, 0.55);
                float fndl = max(0.0, dot(N, fdir)) * fillInt * 0.65;
                diffSum += vec3(0.65, 0.78, 1.0) * fndl;
            }
        }

        float fresnel = pow(clamp(1.0 - max(0.0, dot(N, V)), 0.0, 1.0), 3.0) * rimInt;
        float diffW = 1.0 - 0.55 * metallic;
        vec3 specTint = mix(vec3(1.0), albedo, metallic);

        outRgb = albedo * (ambSum + diffSum * diffW)
               + specSum * specTint
               + vec3(0.55, 0.70, 1.0) * fresnel;
    }

    // Tone-mapping Reinhard suave (paridad con motor CPU)
    outRgb = outRgb / (vec3(1.0) + 0.25 * outRgb);
    outRgb = clamp(outRgb, 0.0, 1.0);

    // Salida RGBA premultiplicada para compositor Deathcore
    outColor = vec4(outRgb * alpha, alpha);
}
