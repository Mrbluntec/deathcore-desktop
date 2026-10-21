#version 450
// ESCRITORIO · Máscara vectorial de una capa (como las de After Effects).
//
// La máscara es un camino: el shader recibe el ALFA del dibujo de la máscara
// (blanco = dentro de la máscara ✓) y lo aplica al alfa de la capa.
//
// La imagen de la capa llega premultiplicada ✓ (como todo el compositor):
// para recortar solo el alfa, el color se desproporciona y se vuelve a
// premultiplicar ✓ (si no, al transparentarlo se oscurecería ✓).
//
// Modos (push constant ✓):
//   0 = sumar (lo normal: recorta por fuera ✓)
//   1 = restar (lo de dentro se queda transparente ✓)
//   2 = intersecar (solo lo que está en los dos ✓)
//   3 = diferencia (lo de uno o de otro, pero no de los dos ✓)
layout(set = 0, binding = 0) uniform sampler2D inputTex; // la capa (premultiplicada)
layout(set = 0, binding = 1) uniform sampler2D maskTex;  // el ALFA de la máscara
layout(push_constant) uniform Params {
    layout(offset = 0) int mode;    // 0 sumar · 1 restar · 2 intersecar · 3 diferencia
    layout(offset = 4) float opacity; // opacidad de la máscara (0..1)
} pc;
layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 outColor;

void main() {
    vec4 c = texture(inputTex, vUv);
    // El alfa de la máscara: 1 dentro ✓, 0 fuera ✓.
    float m = texture(maskTex, vUv).a * pc.opacity;
    float a = c.a;
    float outA;
    if (pc.mode == 1) {              // restar
        outA = a * (1.0 - m);
    } else if (pc.mode == 2) {       // intersecar
        outA = a * m;
    } else if (pc.mode == 3) {       // diferencia
        outA = a * (1.0 - m) + (1.0 - a) * m;
    } else {                         // sumar
        outA = a * m;
    }
    outA = clamp(outA, 0.0, 1.0);
    // El color no cambia: solo se recorta el alfa. Como la capa es
    // premultiplicada, el color hay que desproporcionar y volver a
    // premultiplicar ✓.
    vec3 straight = a > 1e-5 ? c.rgb / a : vec3(0.0);
    outColor = vec4(straight * outA, outA);
}
