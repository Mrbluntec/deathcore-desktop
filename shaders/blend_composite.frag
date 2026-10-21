#version 450
// ESCRITORIO · Modos de fusión de After Effects (los 32) por shader.
//
// Antes solo había 7 modos por shader (Overlay, HardLight, SoftLight,
// ColorDodge, ColorBurn, Difference, Exclusion) para GPUs sin
// VK_EXT_blend_operation_advanced (MoltenVK en Mac). Aquí están los 32 de
// After Effects, con las fórmulas de W3C Compositing Level 1 / PDF y las
// variantes "Classic" de After Effects.
//
// La capa ya viene compuesta EN EL LIENZO con su transformación y opacidad;
// el fondo es todo lo que había debajo. Fórmulas sobre premultiplicado:
//   co = cs·(1−αb) + cb·(1−αs) + αs·αb·B(Cb, Cs)      αo = αs + αb·(1−αs)
// donde B se evalúa sobre el color RECTO (des-premultiplicado).
//
// mode = BlendMode de core/timeline/clip.h:
//    0 Normal        1 Add            2 Multiply       3 Screen
//    4 Darken        5 Lighten        6 Overlay        7 HardLight
//    8 SoftLight     9 ColorDodge    10 ColorBurn    11 Difference
//   12 Exclusion    13 DarkerColor   14 LighterColor 15 LinearBurn
//   16 ClassicColorBurn             17 ClassicColorDodge
//   18 LinearDodge  19 LinearLight   20 VividLight    21 PinLight
//   22 HardMix      23 ClassicDifference
//   24 Subtract     25 Divide        26 Dissolve      27 DancingDissolve
//   28 Hue          29 Saturation    30 Color         31 Luminosity
layout(set = 0, binding = 0) uniform sampler2D inputTex;   // capa (premultiplicada)
layout(set = 0, binding = 1) uniform sampler2D maskTex;    // fondo (premultiplicada)
layout(push_constant) uniform Params { float mode; float time; } pc;
layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 outColor;

// ── luma y saturación ─────────────────────────────────────────────────────
// Los modos no separables (Tono, Saturación, Color, Luminancia) usan los
// pesos del PDF (0,30 / 0,59 / 0,11); "Color más oscuro" y "Color más claro"
// usan los de Rec.709 (0,2126 / 0,7152 / 0,0722). Son dos definiciones
// distintas a propósito: es lo que hace After Effects.
float pdfLum(vec3 c) { return 0.3 * c.r + 0.59 * c.g + 0.11 * c.b; }
float recLum(vec3 c) { return 0.2126 * c.r + 0.7152 * c.g + 0.0722 * c.b; }
float pdfSat(vec3 c) { return max(max(c.r, c.g), c.b) - min(min(c.r, c.g), c.b); }

// PDF "ClipColor": recorta el color a la luminancia que tenía.
vec3 clipColor(vec3 c) {
    float l = pdfLum(c);
    float n = min(min(c.r, c.g), c.b);
    float x = max(max(c.r, c.g), c.b);
    if (n < 0.0) c = l + (c - l) * l / max(l - n, 1e-9);
    if (x > 1.0) {
        l = pdfLum(c);
        c = l + (c - l) * (1.0 - l) / max(x - l, 1e-9);
    }
    return c;
}
vec3 setLum(vec3 c, float l) { return clipColor(c + (l - pdfLum(c))); }
// Reafina el mínimo y el máximo a 0 y s.
vec3 setSat(vec3 c, float s) {
    float mx = max(max(c.r, c.g), c.b);
    float mn = min(min(c.r, c.g), c.b);
    if (mx <= mn) return vec3(0.0);
    return (c - mn) * s / (mx - mn);
}

// ── fórmulas separables ───────────────────────────────────────────────────
float burn(float cb, float cs) {
    if (cb >= 1.0) return 1.0;
    if (cs <= 0.0) return 0.0;
    return 1.0 - min(1.0, (1.0 - cb) / cs);
}
float dodge(float cb, float cs) {
    if (cb <= 0.0) return 0.0;
    if (cs >= 1.0) return 1.0;
    return min(1.0, cb / max(1.0 - cs, 1e-5));
}
float hardLight(float b, float s) {
    return s < 0.5 ? 2.0 * b * s : 1.0 - 2.0 * (1.0 - b) * (1.0 - s);
}
float softLight(float b, float s) {
    float d = (b <= 0.25) ? ((16.0 * b - 12.0) * b + 4.0) * b : sqrt(max(b, 0.0));
    return (s <= 0.5) ? b - (1.0 - 2.0 * s) * b * (1.0 - b) : b + (2.0 * s - 1.0) * (d - b);
}
float vividLight(float cb, float cs) {
    return cs <= 0.5 ? burn(cb, 2.0 * cs) : dodge(cb, 2.0 * (cs - 0.5));
}
// Variantes "Classic" de After Effects (las de antes de CC 2019): no recortan
// los extremos. "Subexponer color clásico" mantiene los negativos en vez de
// recortarlos, y "Sobreexponer color clásico" no fuerza 1 cuando el fondo es
// blanco. Son fórmulas DISTINTAS de las modernas, no un alias.
float classicBurn(float cb, float cs) {
    return cs <= 0.0 ? 0.0 : 1.0 - (1.0 - cb) / cs;
}
float classicDodge(float cb, float cs) {
    return cs >= 1.0 ? 1.0 : min(1.0, cb / max(1.0 - cs, 1e-5));
}

// Los modos separables: B(cb, cs) por canal.
vec3 separable(int m, vec3 cb, vec3 cs) {
    if (m == 4)  return min(cb, cs);                                  // Oscurecer
    if (m == 2)  return cb * cs;                                      // Multiplicar
    if (m == 10) return vec3(burn(cb.r, cs.r), burn(cb.g, cs.g), burn(cb.b, cs.b));
    if (m == 16) return vec3(                                        // Color Burn clásico
                        (cs.r <= 0.0 ? 0.0 : 1.0 - (1.0 - cb.r) / cs.r),
                        (cs.g <= 0.0 ? 0.0 : 1.0 - (1.0 - cb.g) / cs.g),
                        (cs.b <= 0.0 ? 0.0 : 1.0 - (1.0 - cb.b) / cs.b));
    if (m == 15) return max(vec3(0.0), cb + cs - 1.0);                // Subexponer color
    if (m == 1 || m == 18) return cb + cs;                           // Sumar / Sumar (lineal)
    if (m == 5)  return max(cb, cs);                                 // Aclarar
    if (m == 3)  return cb + cs - cb * cs;                            // Pantalla
    if (m == 9)  return vec3(dodge(cb.r, cs.r), dodge(cb.g, cs.g), dodge(cb.b, cs.b));
    if (m == 17) return vec3(                                        // Sobreexponer color clásico
                        (cs.r >= 1.0 ? 1.0 : min(1.0, cb.r / max(1.0 - cs.r, 1e-5))),
                        (cs.g >= 1.0 ? 1.0 : min(1.0, cb.g / max(1.0 - cs.g, 1e-5))),
                        (cs.b >= 1.0 ? 1.0 : min(1.0, cb.b / max(1.0 - cs.b, 1e-5))));
    if (m == 6)  return vec3(hardLight(cs.r, cb.r), hardLight(cs.g, cb.g), hardLight(cs.b, cb.b)); // Superponer
    if (m == 8)  return vec3(softLight(cb.r, cs.r), softLight(cb.g, cs.g), softLight(cb.b, cs.b)); // Luz suave
    if (m == 7)  return vec3(hardLight(cb.r, cs.r), hardLight(cb.g, cs.g), hardLight(cb.b, cs.b)); // Luz fuerte
    if (m == 19) return clamp(cb + 2.0 * cs - 1.0, 0.0, 1.0);         // Luz lineal
    if (m == 20) return vec3(vividLight(cb.r, cs.r), vividLight(cb.g, cs.g), vividLight(cb.b, cs.b));
    if (m == 21) return vec3(                                        // Luz fija
                        (cs.r <= 0.5 ? min(cb.r, 2.0 * cs.r) : max(cb.r, 2.0 * cs.r - 1.0)),
                        (cs.g <= 0.5 ? min(cb.g, 2.0 * cs.g) : max(cb.g, 2.0 * cs.g - 1.0)),
                        (cs.b <= 0.5 ? min(cb.b, 2.0 * cs.b) : max(cb.b, 2.0 * cs.b - 1.0)));
    if (m == 22) return step(vec3(1.0), cb + cs);                    // Mezcla fuerte
    if (m == 11 || m == 23) return abs(cb - cs);                      // Diferencia
    if (m == 12) return cb + cs - 2.0 * cb * cs;                      // Exclusión
    if (m == 24) return max(vec3(0.0), cb - cs);                     // Restar
    if (m == 25) return vec3(                                        // Dividir
                        (cs.r <= 0.0 ? (cb.r > 0.0 ? 1.0 : 0.0) : cb.r / cs.r),
                        (cs.g <= 0.0 ? (cb.g > 0.0 ? 1.0 : 0.0) : cb.g / cs.g),
                        (cs.b <= 0.0 ? (cb.b > 0.0 ? 1.0 : 0.0) : cb.b / cs.b));
    return cs;                                                        // Normal
}

// Los modos no separables.
vec3 nonSeparable(int m, vec3 cb, vec3 cs) {
    if (m == 28) return setLum(setSat(cs, pdfSat(cb)), pdfLum(cb));  // Tono
    if (m == 29) return setLum(setSat(cb, pdfSat(cs)), pdfLum(cb));   // Saturación
    if (m == 30) return setLum(cs, pdfLum(cb));                      // Color
    if (m == 31) return setLum(cb, pdfLum(cs));                      // Luminancia
    return cs;
}

// Ruido entero por píxel (para Disolver): determinista, sin textura.
float pixelNoise(vec2 p, float seed) {
    uvec2 q = uvec2(ivec2(floor(p)));
    uint n = q.x * 1973u + q.y * 9277u + uint(seed) * 26699u;
    n = (n ^ (n >> 15u)) * 2246822519u;
    n = (n ^ (n >> 13u)) * 3266489917u;
    n = n ^ (n >> 16u);
    return float(n) / 4294967296.0;
}

void main() {
    vec4 s = texture(inputTex, vUv);
    vec4 b = texture(maskTex, vUv);
    int m = int(pc.mode + 0.5);

    // Disolver / Disolver bailando: cada píxel se queda con la capa o con el
    // fondo según un umbral. El umbral es la opacidad de la capa (que ya está
    // aplicada en su alfa). "Bailando" mueve el patrón con el tiempo.
    if (m == 26 || m == 27) {
        float seed = (m == 27) ? floor(pc.time * 12.0) : 0.0;
        float r = pixelNoise(gl_FragCoord.xy, seed);
        float th = clamp(s.a, 0.0, 1.0);
        if (r < th) {
            vec3 sc = s.a > 1e-5 ? s.rgb / s.a : vec3(0.0);
            outColor = vec4(sc, 1.0);
        } else {
            outColor = b;
        }
        return;
    }

    float sa = s.a, da = b.a;
    if (sa <= 0.0) { outColor = b; return; }
    if (da <= 0.0) { outColor = s; return; }

    vec3 Cs = s.rgb / sa;   // color recto de la capa
    vec3 Cb = b.rgb / da;   // color recto del fondo
    Cs = clamp(Cs, 0.0, 1.0);
    Cb = clamp(Cb, 0.0, 1.0);

    float ao = sa + da * (1.0 - sa);
    vec3 co;

    // Los modos "Classic" de After Effects (Subexponer/Sobreexponer/Diferencia
    // clásicos) se aplican a plena intensidad y se mezclan por la opacidad:
    // el color de la capa se desvanece hacia el color neutro según su
    // cobertura ANTES de aplicar la fórmula. Sin esto, a opacidad parcial el
    // resultado difiere de After Effects.
    float neutral = -1.0;
    if (m == 16) neutral = 1.0;      // Color Burn clásico → neutro blanco
    if (m == 17 || m == 23) neutral = 0.0;  // Sobreexponer/Diferencia clásicos → negro

    if (neutral >= 0.0) {
        vec3 cs2 = mix(vec3(neutral), Cs, sa);
        vec3 B = (m == 16) ? vec3(classicBurn(Cb.r, cs2.r), classicBurn(Cb.g, cs2.g), classicBurn(Cb.b, cs2.b))
              : (m == 17) ? vec3(classicDodge(Cb.r, cs2.r), classicDodge(Cb.g, cs2.g), classicDodge(Cb.b, cs2.b))
                          : abs(Cb - cs2);
        // El color de la mezcla NO se recorta aquí (los modos "Classic" pueden
        // dar negativos, como en After Effects): lo que se recorta es el
        // resultado final, que va a un destino de 8 bits.
        co = (1.0 - da) * s.rgb + da * B;
    } else if (m == 13) {            // Color más oscuro
        vec3 pick = recLum(Cs) < recLum(Cb) ? Cs : Cb;
        co = (1.0 - da) * s.rgb + (1.0 - sa) * b.rgb + sa * da * pick;
    } else if (m == 14) {            // Color más claro
        vec3 pick = recLum(Cs) > recLum(Cb) ? Cs : Cb;
        co = (1.0 - da) * s.rgb + (1.0 - sa) * b.rgb + sa * da * pick;
    } else if (m >= 28 && m <= 31) {
        vec3 B = nonSeparable(m, Cb, Cs);
        co = (1.0 - da) * s.rgb + (1.0 - sa) * b.rgb + sa * da * B;
    } else {
        // La mezcla no se recorta (puede pasar de 1, como "Sumar"); se recorta
        // el color final, que es lo que va a un destino de 8 bits. Es el
        // criterio de After Effects y de W3C Compositing.
        vec3 B = separable(m, Cb, Cs);
        co = (1.0 - da) * s.rgb + (1.0 - sa) * b.rgb + sa * da * B;
    }
    outColor = vec4(clamp(co, 0.0, 1.0), ao);
}
