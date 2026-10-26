#version 450
// Timewarp (After Effects) — re-muestrea la capa entre dos fotogramas.
//
// binding 0 = el fotograma ACTUAL (el que entregó el decodificador)
// binding 1 = el fotograma VECINO (el siguiente en la fuente)
//
// La fracción dice dónde cae el instante pedido entre los dos:
//   0 = en el fotograma actual · 1 = en el vecino.
//
// Los tres métodos de After Effects:
//   0 · fotogramas enteros: se muestra el fotograma entero más cercano
//   1 · mezcla: disolvencia entre los dos fotogramas
//   2 · movimiento de píxeles: la disolvencia busca el desplazamiento que
//       corresponde a cada bloque, así el movimiento no sale "fantasma"
//
// La búsqueda del movimiento es POR BLOQUES (como la de After Effects y la de
// EffectCraft, crates/effects/src/time_fx.rs): todos los píxeles de un bloque
// comparten el mismo vector. Es lo que hace que el resultado sea estable en
// vez de un ruido de píxel a píxel.
layout(set = 0, binding = 0) uniform sampler2D inputTex;   // el actual
layout(set = 0, binding = 1) uniform sampler2D neighbourTex; // el vecino
layout(push_constant) uniform Params {
    layout(offset = 0) float method;     // 0 enteros · 1 mezcla · 2 movimiento
    layout(offset = 4) float fraction;   // 0..1
    layout(offset = 8) float radius;     // radio de búsqueda (píxeles)
    layout(offset = 12) float blockSize; // lado del bloque (píxeles)
    layout(offset = 16) vec2 size;       // el lienzo, en píxeles
} pc;
layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 outColor;

// Los pesos del gris: los mismos de EffectCraft (0,30 / 0,59 / 0,11) — el
// ojo es mucho más sensible al verde que al rojo o al azul.
const vec3 kWeights = vec3(0.30, 0.59, 0.11);

float luma(vec3 c) { return dot(c, kWeights); }

// La diferencia entre el fotograma actual y el vecino, con el vecino
// desplazado `d` píxeles.
float diffAt(vec2 uv, vec2 d) {
    vec2 o = d / pc.size;
    return abs(luma(texture(inputTex, uv).rgb) - luma(texture(neighbourTex, uv + o).rgb));
}

// El vector de movimiento del bloque al que pertenece el píxel: el
// desplazamiento (en píxeles) que hace que el actual encaje con el vecino.
vec2 estimateFlow(vec2 uv) {
    float bs = max(1.0, pc.blockSize);
    // El centro del bloque (en UV): todos sus píxeles comparten el vector.
    vec2 p = uv * pc.size;
    vec2 cuv = (floor(p / bs) + 0.5) * bs / pc.size;
    int R = int(max(0.0, pc.radius));
    vec2 best = vec2(0.0);
    float bestErr = 1e9;
    for (int dy = -R; dy <= R; dy++) {
        for (int dx = -R; dx <= R; dx++) {
            vec2 d = vec2(float(dx), float(dy));
            float e = diffAt(cuv, d);
            if (e < bestErr) { bestErr = e; best = d; }
        }
    }
    return best;
}

void main() {
    vec4 cur = texture(inputTex, vUv);
    if (pc.method < 0.5) {
        // Fotogramas enteros: el más cercano de los dos, sin mezclar.
        outColor = pc.fraction < 0.5 ? cur : texture(neighbourTex, vUv);
        return;
    }
    float w = clamp(pc.fraction, 0.0, 1.0);
    vec2 d = vec2(0.0);
    if (pc.method > 1.5) d = estimateFlow(vUv);
    // El instante pedido cae entre los dos fotogramas: cada uno se desplaza
    // con el vector de movimiento en proporción a su peso.
    vec4 a = texture(inputTex,    vUv - w * d / pc.size);
    vec4 b = texture(neighbourTex, vUv + (1.0 - w) * d / pc.size);
    outColor = mix(a, b, w);
}
