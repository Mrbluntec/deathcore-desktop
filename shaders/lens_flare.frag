#version 450
// Optical Lens Flare (estilo After Effects / Optical Flares): destello óptico
// con núcleo solar, haz anamórfico horizontal y fantasmas de iris cromáticos.
layout(set = 0, binding = 0) uniform sampler2D inputTex;
layout(push_constant) uniform Params {
    layout(offset = 0)  float centerX;    // posición X (0..1)
    layout(offset = 4)  float centerY;    // posición Y (0..1)
    layout(offset = 8)  float intensity;  // intensidad global (0..3.0)
    layout(offset = 12) float anamorphic; // fuerza del haz anamórfico (0..2.0)
    layout(offset = 16) float warmth;     // temperatura (-1 frío/azul .. +1 cálido/dorado)
} pc;
layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 outColor;

void main() {
    vec4 src = texture(inputTex, vUv);
    vec2 res = vec2(max(textureSize(inputTex, 0), ivec2(1)));
    float asp = res.x / max(1.0, res.y);

    vec2 c = vec2(pc.centerX, pc.centerY);
    vec2 d = (vUv - c) * vec2(asp, 1.0);
    float dist = length(d);

    // Paleta óptica según warmth
    vec3 coolCol = vec3(0.38, 0.68, 1.0);
    vec3 warmCol = vec3(1.0, 0.76, 0.42);
    vec3 tint = mix(coolCol, warmCol, clamp(pc.warmth * 0.5 + 0.5, 0.0, 1.0));

    // 1. Núcleo brillante + halo exponencial
    float core = exp(-dist * 18.0) * 1.6 + exp(-dist * 4.2) * 0.55;
    // 2. Rayos estelares sutiles
    float ang = atan(d.y, d.x);
    float rays = pow(abs(cos(ang * 6.0)), 14.0) * exp(-dist * 5.0) * 0.45;
    // 3. Haz anamórfico horizontal
    float streak = exp(-abs(d.y) * 42.0) * exp(-abs(d.x) * 1.8) * max(0.0, pc.anamorphic);

    // 4. Fantasmas de iris reflejados respecto al centro del lienzo
    vec2 axis = vec2(0.5) - c;
    vec3 ghosts = vec3(0.0);
    float offsets[4] = float[4](0.55, 1.15, 1.7, 2.25);
    float sizes[4]   = float[4](0.045, 0.085, 0.055, 0.12);
    vec3  cols[4]    = vec3[4](vec3(0.35, 0.85, 1.0), vec3(0.65, 0.45, 1.0), vec3(1.0, 0.65, 0.35), vec3(0.3, 0.95, 0.75));
    for (int i = 0; i < 4; ++i) {
        vec2 gp = c + axis * offsets[i];
        float gd = length((vUv - gp) * vec2(asp, 1.0));
        float ring = smoothstep(sizes[i], sizes[i] * 0.55, gd) * (0.35 + 0.65 * smoothstep(sizes[i] * 0.2, sizes[i] * 0.85, gd));
        ghosts += cols[i] * ring * 0.22;
    }

    vec3 flare = (vec3(1.0) * core * 0.7 + tint * (core * 0.6 + rays + streak) + ghosts) * max(0.0, pc.intensity);
    // Composición aditiva preservando alfa original (o elevando alfa en zonas transparentes)
    float flareLuma = clamp(dot(flare, vec3(0.299, 0.587, 0.114)), 0.0, 1.0);
    vec3 rgb = clamp(src.rgb + flare, vec3(0.0), vec3(4.0));
    outColor = vec4(rgb, clamp(max(src.a, flareLuma), 0.0, 1.0));
}
