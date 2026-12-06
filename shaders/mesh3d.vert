#version 450

layout(location = 0) in vec3 inPos;
layout(location = 1) in vec3 inNormal;
layout(location = 2) in vec2 inUv;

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

layout(push_constant) uniform DrawPush {
    mat4 world;
    vec4 baseTint;  // rgb = material baseColor * tint, a = material alpha
    vec4 pbrParams; // x = metallic, y = roughness, z = rimIntensity, w = acceptLights (0/1)
    vec4 modeFlags; // x = wireframe (0/1), yzw = wireColor
} uDraw;

layout(location = 0) out vec3 vWorldPos;
layout(location = 1) out vec3 vWorldNormal;
layout(location = 2) out vec2 vUv;
layout(location = 3) out vec4 vShadowClip;

void main() {
    vec4 worldPos = uDraw.world * vec4(inPos, 1.0);
    vWorldPos = worldPos.xyz;

    mat3 world3 = mat3(uDraw.world);
    mat3 normalMat = transpose(inverse(world3));
    vec3 wn = normalMat * inNormal;
    float wlen = length(wn);
    vWorldNormal = (wlen > 1e-6) ? (wn / wlen) : vec3(0.0, 1.0, 0.0);

    vUv = inUv;
    vShadowClip = uScene.shadowViewProj * worldPos;
    vec4 clipPos = uScene.viewProj * worldPos;
    if (uScene.depthMap.x > 0.5 && clipPos.w > 1e-4) {
        float zNdc = clamp(uScene.depthMap.y + uScene.depthMap.z / clipPos.w, 0.0001, 0.9999);
        clipPos.z = zNdc * clipPos.w;
    }
    gl_Position = clipPos;
}
