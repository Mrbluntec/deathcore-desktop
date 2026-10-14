#version 450
// Ruedas de color (lift / gamma / gain / offset) al estilo de las suites de
// etalonaje: cada rueda empuja el color de sombras, medios o luces sin mover
// la luminancia (el disco da un desplazamiento de crominancia) y su anillo
// (w) sube o baja el brillo de ese rango. Más saturación global.
// Fórmula estándar de "primarias": out = (gain · (c + lift · (1 − c)))^(1/gamma) + offset.
layout(set = 0, binding = 0) uniform sampler2D inputTex;
layout(push_constant) uniform Push {
    vec4 lift;    // rgb = crominancia (−1..1), w = brillo de sombras
    vec4 gamma;   // ídem, medios tonos
    vec4 gain;    // ídem, luces
    vec4 offset;  // rgb = desplazamiento global, w = saturación (1 = neutra)
} pc;
layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 outColor;

void main() {
    vec4 src = texture(inputTex, vUv);
    float a = max(src.a, 1e-5);
    vec3 c = clamp(src.rgb / a, 0.0, 1.0);                      // sin premultiplicar
    vec3 lift = (pc.lift.rgb + pc.lift.w) * 0.25;
    vec3 gain = 1.0 + (pc.gain.rgb + pc.gain.w) * 0.5;
    vec3 gam = exp2(-(pc.gamma.rgb + pc.gamma.w) * 0.8);        // >1 aclara los medios
    c = gain * (c + lift * (1.0 - c));
    c = pow(max(c, vec3(0.0)), gam);
    c += pc.offset.rgb * 0.15;
    float y = dot(c, vec3(0.2126, 0.7152, 0.0722));
    c = mix(vec3(y), c, pc.offset.w);
    outColor = vec4(clamp(c, 0.0, 1.0) * src.a, src.a);
}
