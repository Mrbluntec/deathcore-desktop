#version 450
layout(set = 0, binding = 0) uniform sampler2D inputTex;
layout(push_constant) uniform Push {
    float curvature;  // Curvatura del tubo (0.0..0.25)
    float scanlines;  // Scanlines (0.0..1.0)
    float vignette;   // Viñeta (0.0..1.0)
    float uTime;      // Tiempo
} pc;
layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 outColor;

void main() {
    vec2 uv = vUv - 0.5;
    float rsq = dot(uv, uv);
    uv = uv * (1.0 + pc.curvature * rsq) + 0.5;

    if (uv.x < 0.0 || uv.x > 1.0 || uv.y < 0.0 || uv.y > 1.0) {
        outColor = vec4(0.0, 0.0, 0.0, 1.0);
        return;
    }

    float r = texture(inputTex, uv + vec2(0.001, 0.0)).r;
    float g = texture(inputTex, uv).g;
    float b = texture(inputTex, uv - vec2(0.001, 0.0)).b;
    vec3 col = vec3(r, g, b);

    float sl = sin(uv.y * 600.0) * 0.5 + 0.5;
    col *= (1.0 - pc.scanlines * 0.25 * (1.0 - sl));

    vec2 vUvNorm = (uv - 0.5) * 2.0;
    float vig = 1.0 - dot(vUvNorm, vUvNorm) * (0.25 * pc.vignette);
    col *= clamp(vig, 0.0, 1.0);

    float flicker = sin(pc.uTime * 60.0) * 0.015;
    col += flicker;

    outColor = vec4(clamp(col, 0.0, 1.0), texture(inputTex, uv).a);
}
