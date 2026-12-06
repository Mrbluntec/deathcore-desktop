#version 450

layout(location = 0) in vec3 inPos;
layout(location = 1) in vec3 inNormal;
layout(location = 2) in vec2 inUv;

layout(push_constant) uniform ShadowPush {
    mat4 shadowMvp; // shadowViewProj * world (o viewProj * world en depth pre-pass)
    vec4 depthMap;  // x = customDepth (0/1), y = alpha, z = beta, w = 0
} uShadow;

void main() {
    vec4 clipPos = uShadow.shadowMvp * vec4(inPos, 1.0);
    if (uShadow.depthMap.x > 0.5 && clipPos.w > 1e-4) {
        float zNdc = clamp(uShadow.depthMap.y + uShadow.depthMap.z / clipPos.w, 0.0001, 0.9999);
        clipPos.z = zNdc * clipPos.w;
    }
    gl_Position = clipPos;
}
