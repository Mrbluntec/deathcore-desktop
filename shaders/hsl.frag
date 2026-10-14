#version 450
// HSL selectivo de 8 bandas de color (Rojo, Naranja, Amarillo, Verde, Cian,
// Azul, Violeta, Magenta) — cada banda tiene su propio desplazamiento de
// Tono/Saturación/Luz y "jala" los píxeles cuyo matiz cae cerca de su centro,
// con caída triangular de ±45° para que las bandas se mezclen suave entre sí
// en vez de cortar en un borde duro. Mismo concepto que el "HSL qualifier"
// de cualquier grading suite (DaVinci, Premiere) — implementación propia
// para nuestro pipeline de push-constants Vulkan.
layout(set = 0, binding = 0) uniform sampler2D inputTex;
layout(push_constant) uniform Push {
    // 8 bandas × (hue, sat, light), -100..100 cada una. std430: array de
    // floats escalares ocupa 4 bytes por elemento (sin padding a vec4 acá
    // porque no usamos arrays de vec — todo son floats sueltos consecutivos).
    float hue[8];
    float sat[8];
    float light[8];
} pc; // 8*3*4 = 96 bytes, dentro del límite garantizado de 128
layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 outColor;

// ---------------------------------------------------------------------------
// Conversión sRGB<->Linear (IEC 61966-2-1, con tramo lineal cerca de 0),
// portada de MogaCoreFilm shaders/color/light.frag. El ajuste de "Luz" (L)
// por banda es una operación fotométrica (offset aditivo de luminancia) y
// debe hacerse en espacio lineal para ser perceptualmente correcta; Hue/Sat
// se mantienen sobre HSV derivado del valor ya linealizado.
//
// AVISO: cambia el resultado visual de ajustes de Luz/Saturación guardados
// en proyectos existentes — más preciso, pero visualmente distinto al look
// previo. Revisar grades ya hechos con esta banda.
// ---------------------------------------------------------------------------
vec3 srgbToLinear(vec3 c) {
    vec3 linearLow = c / 12.92;
    vec3 linearHigh = pow((c + 0.055) / 1.055, vec3(2.4));
    return mix(linearHigh, linearLow, lessThanEqual(c, vec3(0.04045)));
}
vec3 linearToSrgb(vec3 c) {
    vec3 srgbLow = c * 12.92;
    vec3 srgbHigh = 1.055 * pow(c, vec3(1.0 / 2.4)) - 0.055;
    return mix(srgbHigh, srgbLow, lessThanEqual(c, vec3(0.0031308)));
}

// RGB<->HSV sin branching (fórmulas de dominio público, usadas en
// prácticamente todo shader GLSL que necesita HSV por píxel).
vec3 rgb2hsv(vec3 c) {
    vec4 K = vec4(0.0, -1.0 / 3.0, 2.0 / 3.0, -1.0);
    vec4 p = mix(vec4(c.bg, K.wz), vec4(c.gb, K.xy), step(c.b, c.g));
    vec4 q = mix(vec4(p.xyw, c.r), vec4(c.r, p.yzx), step(p.x, c.r));
    float d = q.x - min(q.w, q.y);
    float e = 1.0e-10;
    return vec3(abs(q.z + (q.w - q.y) / (6.0 * d + e)), d / (q.x + e), q.x);
}
vec3 hsv2rgb(vec3 c) {
    vec4 K = vec4(1.0, 2.0 / 3.0, 1.0 / 3.0, 3.0);
    vec3 p = abs(fract(c.xxx + K.xyz) * 6.0 - K.www);
    return c.z * mix(K.xxx, clamp(p - K.xxx, 0.0, 1.0), c.y);
}

void main() {
    vec4 c = texture(inputTex, vUv);
    vec3 hsv = rgb2hsv(srgbToLinear(c.rgb));
    float hueDeg = hsv.x * 360.0;

    // Centros de matiz de cada banda, en grados (0=rojo, avanzando por el
    // círculo de color estándar).
    float centers[8] = float[8](0.0, 30.0, 60.0, 120.0, 180.0, 240.0, 270.0, 330.0);

    float hueShift = 0.0, satShift = 0.0, lightShift = 0.0;
    for (int i = 0; i < 8; i++) {
        float d = abs(hueDeg - centers[i]);
        d = min(d, 360.0 - d); // distancia circular, no lineal
        float w = max(0.0, 1.0 - d / 45.0); // caída triangular a ±45°
        hueShift += pc.hue[i] * w;
        satShift += pc.sat[i] * w;
        lightShift += pc.light[i] * w;
    }

    hsv.x = fract((hueDeg + hueShift * 0.3) / 360.0); // rango ±100 -> ±30°
    hsv.y = clamp(hsv.y * (1.0 + satShift / 100.0), 0.0, 1.0);
    hsv.z = clamp(hsv.z + lightShift / 200.0, 0.0, 1.0);

    outColor = vec4(linearToSrgb(hsv2rgb(hsv)), c.a);
}
