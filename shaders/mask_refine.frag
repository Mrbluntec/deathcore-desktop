#version 450
// ESCRITORIO · Refinado de una máscara vectorial EN LA GPU (After Effects).
//
// El rasterizador de caminos (path_renderer) deja la COBERTURA del camino en
// el alfa de una imagen (1 dentro, 0 fuera, con MSAA en el borde). Este pase
// le da lo que antes solo sabía hacer el rasterizador de CPU:
//
//   · DIFUMINADO (feather) y ENGORDE (expansion): un desenfoque de caja
//     separable (dos pases: X y luego Y) de radio R = feather + |expansion|.
//     Sobre un borde recto, la caja deja una rampa LINEAL de anchura 2R
//     centrada en el borde (c = 0.5 − d / 2R a una distancia d hacia fuera).
//     Así, el engorde es un cambio de nivel EXACTO: el nuevo borde (c' = 0.5)
//     está en c = center = 0.5 − expansion / 2R, y la rampa conserva la
//     anchura del difuminado (halfW = max(feather, 0.5 px) / 2R).
//   · INVERTIR y OPACIDAD de la máscara.
//   · COMBINAR con las máscaras anteriores de la capa (modos de AE: sumar,
//     restar, intersecar, diferencia), en un acumulador.
//
// stage 0: solo el desenfoque horizontal (sale la cobertura desenfocada).
// stage 1: desenfoque vertical + nivel + invertir + opacidad + combinar.
//
// La salida es blanco premultiplicado: vec4(M) (mask_composite lee el alfa).
layout(set = 0, binding = 0) uniform sampler2D inputTex;  // cobertura (alfa)
layout(set = 0, binding = 1) uniform sampler2D accumTex;  // acumulador previo (alfa)
layout(push_constant) uniform Params {
    float dirX;      // paso de un texel en X (stage 0) o 0
    float dirY;      // paso de un texel en Y (stage 1) o 0
    float radius;    // radio de la caja, en píxeles (0 = sin desenfoque)
    float center;    // nivel del nuevo borde (0.5 = sin engorde)
    float halfW;     // media anchura de la rampa, en unidades de cobertura
    float opacity;   // opacidad de la máscara (0..1)
    int stage;       // 0 = desenfoque X · 1 = desenfoque Y + todo lo demás
    int invert;      // 1 = invertir la máscara
    int mode;        // 0 sumar · 1 restar · 2 intersecar · 3 diferencia
    int first;       // 1 = es la primera máscara de la capa (sin acumulador)
} pc;
layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 outColor;

float boxBlur(vec2 dir) {
    if (pc.radius < 0.5) return texture(inputTex, vUv).a;
    // Hasta 48 muestras por lado; con radios mayores se espacian (el filtro
    // lineal del sampler rellena el hueco entre muestras).
    int n = int(min(ceil(pc.radius), 48.0));
    float stepPx = pc.radius / float(n);
    float sum = 0.0;
    for (int k = -n; k <= n; ++k)
        sum += texture(inputTex, vUv + dir * (float(k) * stepPx)).a;
    return sum / float(2 * n + 1);
}

void main() {
    if (pc.stage == 0) {
        float c = boxBlur(vec2(pc.dirX, 0.0));
        outColor = vec4(c);
        return;
    }
    float c = boxBlur(vec2(0.0, pc.dirY));
    float lo = pc.center - pc.halfW;
    float m = clamp((c - lo) / max(2.0 * pc.halfW, 1e-5), 0.0, 1.0);
    if (pc.invert != 0) m = 1.0 - m;
    m *= clamp(pc.opacity, 0.0, 1.0);

    // El acumulador: la primera máscara empieza de vacío (sumar, diferencia)
    // o de lleno (restar, intersecar), como en After Effects.
    float prev = pc.first != 0 ? ((pc.mode == 1 || pc.mode == 2) ? 1.0 : 0.0)
                               : texture(accumTex, vUv).a;
    float M;
    if (pc.mode == 1)      M = prev * (1.0 - m);          // restar
    else if (pc.mode == 2) M = prev * m;                  // intersecar
    else if (pc.mode == 3) M = prev + m - 2.0 * prev * m; // diferencia
    else                   M = prev + m - prev * m;       // sumar (unión)
    M = clamp(M, 0.0, 1.0);
    outColor = vec4(M);
}
