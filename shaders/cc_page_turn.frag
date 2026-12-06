#version 450
// CC Page Turn (After Effects CycoreFX): doblez de página en cilindro 3D
// animable con sombreado del reverso.
layout(set = 0, binding = 0) uniform sampler2D inputTex;
layout(push_constant) uniform Params {
    layout(offset = 0)  float foldProgress; // progreso del doblez (0..1)
    layout(offset = 4)  float angleDeg;     // ángulo del pliegue (-60..60)
    layout(offset = 8)  float radius;       // radio del cilindro de giro (0.04..0.35)
    layout(offset = 12) float backOpacity;  // oscurecimiento/transparencia del reverso (0.2..1.0)
} pc;
layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 outColor;

void main() {
    float prog = clamp(pc.foldProgress, 0.0, 1.0);
    if (prog <= 1e-4) {
        outColor = texture(inputTex, vUv);
        return;
    }
    float ang = radians(clamp(pc.angleDeg, -60.0, 60.0));
    vec2 dir = normalize(vec2(cos(ang), sin(ang)));
    vec2 perp = vec2(-dir.y, dir.x);

    // Línea de pliegue cruzando la diagonal de (1,1) hacia (-0.5,-0.5)
    float foldLine = mix(1.42, -0.45, prog);
    float coord = dot(vUv - vec2(0.5), dir) + 0.5;
    float d = coord - foldLine;

    float R = clamp(pc.radius, 0.03, 0.4);
    if (d <= 0.0) {
        // Parte sin doblar: proyecta sombra suave junto al pliegue
        vec4 col = texture(inputTex, vUv);
        float sh = smoothstep(-R * 1.4, 0.0, d);
        col.rgb *= (1.0 - 0.45 * sh);
        outColor = col;
        return;
    }
    if (d < 3.14159265 * R * 0.5) {
        // Curva cilíndrica frontal + trasera
        float theta = d / R;
        float wrapped = foldLine + sin(theta) * R;
        vec2 uvFront = vUv + dir * (wrapped - coord);
        float shade = 0.72 + 0.28 * cos(theta);
        if (uvFront.x >= 0.0 && uvFront.x <= 1.0 && uvFront.y >= 0.0 && uvFront.y <= 1.0) {
            vec4 c = texture(inputTex, uvFront);
            outColor = vec4(c.rgb * shade, c.a);
            return;
        }
    }
    // Reverso de la hoja reflejado respecto a la línea de pliegue
    vec2 mirrored = vUv - dir * (2.0 * d);
    if (mirrored.x >= 0.0 && mirrored.x <= 1.0 && mirrored.y >= 0.0 && mirrored.y <= 1.0) {
        vec4 back = texture(inputTex, mirrored);
        float backSh = 0.55 + 0.35 * smoothstep(0.0, R * 2.0, d);
        float op = clamp(pc.backOpacity, 0.1, 1.0);
        outColor = vec4(mix(vec3(0.85, 0.88, 0.95) * back.a, back.rgb, 0.45) * backSh * op, back.a * op);
        return;
    }
    outColor = vec4(0.0);
}
