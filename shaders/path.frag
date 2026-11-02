#version 450
// El color del camino: PLANO (como siempre ✓) o DEGRADADO (lineal o radial,
// con hasta cuatro paradas: las que caben en el push constant ✓).
//
// En el pase de stencil la escritura de color está desactivada; en el pase
// de cobertura se pinta el color del relleno o del trazo. El color sale
// PREMULTIPLICADO (como todo el compositor ✓), también en el degradado ✓.
//
// El degradado lineal: la proyección del punto sobre el tramo p0→p1. El
// radial: la distancia al centro, partida por el radio (la distancia
// p0→p1 ✓). Con p0 == p1 sale la primera parada (el tramo degenerado no
// puede hacer NaN ✓).
layout(push_constant) uniform Push {
    vec4 frame;      // xy = escala, zw = desplazamiento NDC
    vec4 grad;       // xy = p0, zw = p1
    vec4 gmode;      // x = tipo, y = nº paradas, z = alfa global
    vec4 stops[4];   // x = posición, yzw = rgb (el color plano va en el hueco
                     // de la primera: x = alfa, yzw = rgb premultiplicado ✓)
    vec4 stopAlpha;  // xyzw = el alfa de cada parada
} pc;
layout(location = 0) in vec2 vPos;
layout(location = 0) out vec4 outColor;

// La parada i (0..3), ya PREMULTIPLICADA ✓ (van en RGBA recto; la mezcla del
// compositor es premultiplicada ✓).
vec4 stopAt(int i) {
    vec4 c = i <= 0 ? vec4(pc.stops[0].yzw, pc.stopAlpha.x)
           : i == 1 ? vec4(pc.stops[1].yzw, pc.stopAlpha.y)
           : i == 2 ? vec4(pc.stops[2].yzw, pc.stopAlpha.z)
                    : vec4(pc.stops[3].yzw, pc.stopAlpha.w);
    c.rgb *= c.a;
    return c;
}

void main() {
    const int kind = int(pc.gmode.x + 0.5);
    // El color PLANO: premultiplicado, en el hueco de la primera parada ✓.
    if (kind == 0) { outColor = vec4(pc.stops[0].yzw, pc.stops[0].x); return; }
    float t;
    if (kind == 1) {
        const vec2 dir = pc.grad.zw - pc.grad.xy;
        t = dot(vPos - pc.grad.xy, dir) / max(dot(dir, dir), 1e-8);
    } else {
        t = length(vPos - pc.grad.xy) / max(length(pc.grad.zw - pc.grad.xy), 1e-4);
    }
    t = clamp(t, 0.0, 1.0);
    // El tramo que contiene el punto: la ÚLTIMA parada con posición ≤ t
    // (las paradas van ordenadas ✓: las ordena quien dibuja ✓). Antes de la
    // primera parada y después de la última, la parada del borde ✓.
    const int n = int(pc.gmode.y + 0.5);
    int i = 0;
    if (n > 1 && pc.stops[1].x <= t) i = 1;
    if (n > 2 && pc.stops[2].x <= t) i = 2;
    if (n > 3 && pc.stops[3].x <= t) i = 3;
    if (i >= n - 1) { outColor = stopAt(max(n - 1, 0)) * pc.gmode.z; return; }
    const vec4 ca = stopAt(i);
    const vec4 cb = stopAt(i + 1);
    const float ta = i == 0 ? pc.stops[0].x : i == 1 ? pc.stops[1].x : pc.stops[2].x;
    const float tb = i == 0 ? pc.stops[1].x : i == 1 ? pc.stops[2].x : pc.stops[3].x;
    const float f = tb > ta ? clamp((t - ta) / (tb - ta), 0.0, 1.0) : 0.0;
    outColor = mix(ca, cb, f) * pc.gmode.z;
}
