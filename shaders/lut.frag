#version 450
// Fase U: LUT de color real vía "identity strip" estilo Hald CLUT — mismo
// formato que usa AuraPlay (LutSheet.kt: "identity strip 512x512") y la
// mayoría de LUTs gratuitas descargables online. Nivel 8: la imagen es un
// grid de 8x8 tiles de 64x64 px cada uno (512x512 total). Cada tile fija el
// canal AZUL (índice de tile en orden raster, 0..63); dentro de un tile los
// ejes X/Y del propio tile son los canales R/G (también 0..63 niveles).
//
// El eje Azul salta de tile en tile. Antes se resolvía R/G con el filtro
// bilinear nativo del sampler y B con un mix manual (equivalente a
// trilineal, las 8 esquinas del cubo unitario). Portado desde
// MogaCoreFilm (shaders/color/lut3d.frag) el algoritmo de interpolación
// TETRAÉDRICA: en vez de mezclar las 8 esquinas del cubo con pesos
// producto (trilineal), el cubo unitario (r,g,b fraccionarios) se divide
// en 6 tetraedros según el orden relativo de f.r/f.g/f.b y solo se
// mezclan las 4 esquinas relevantes de ese tetraedro. Reduce artefactos
// de banding/color-bleed frente a trilineal, sobre todo en LUTs con
// curvas fuertes por canal.
//
// Adaptación de formato: lut3d.frag asume sampler3D con texture() directo
// sobre las 8 esquinas del texel LUT. Acá no hay textura 3D nativa —el
// LUT es un "identity strip" 2D (Hald CLUT, grid de GRID x GRID tiles de
// LEVELS x LEVELS texeles) — así que se reemplaza cada texture(lut3d, uvw)
// por un fetch manual: dado (ir,ig,ib) entero, se calcula a qué tile cae
// ib y qué texel (ir,ig) dentro del tile, siempre muestreando en el
// CENTRO exacto del texel (+0.5) para que el sampler LINEAR devuelva el
// valor puntual sin mezclar con vecinos (mismo truco que ya usaba el
// código anterior para bFloor/bCeil, generalizado a las 8 esquinas).
layout(set = 0, binding = 0) uniform sampler2D inputTex;
layout(set = 0, binding = 1) uniform sampler2D lutTex; // identity strip NxN (asume nivel 8 = 512x512)
layout(push_constant) uniform Push { float intensity; } pc;
layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 outColor;

const float GRID = 8.0;      // tiles por lado
const float LEVELS = 64.0;   // niveles por canal dentro de cada tile (GRID*GRID)

// Fetch puntual de una esquina del cubo LUT (ir,ig,ib en [0, LEVELS-1])
// sobre el identity strip 2D. Reemplaza el texture(sampler3D, uvw) de
// MogaCoreFilm.
vec3 fetchLutCorner(vec3 idx) {
    float ib = clamp(idx.b, 0.0, LEVELS - 1.0);
    vec2 tile = vec2(mod(ib, GRID), floor(ib / GRID));
    vec2 rg = clamp(idx.rg, 0.0, LEVELS - 1.0) + 0.5; // +0.5: centro de texel
    vec2 uv = (tile * LEVELS + rg) / (GRID * LEVELS);
    return texture(lutTex, uv).rgb;
}

// Interpolación tetraédrica (portada de MogaCoreFilm shaders/color/lut3d.frag,
// tetrahedralInterpolate), operando en el mismo espacio de color en el que
// llega "c" (sRGB, sin linealizar — no se toca para no romper LUTs ya
// importados por el usuario que asumen aplicarse directo sobre sRGB).
vec3 tetrahedralInterpolate(vec3 c) {
    vec3 cScaled = clamp(c, 0.0, 1.0) * (LEVELS - 1.0);
    vec3 cMin = floor(cScaled);
    vec3 f = cScaled - cMin;

    vec3 c000 = fetchLutCorner(cMin + vec3(0.0, 0.0, 0.0));
    vec3 c100 = fetchLutCorner(cMin + vec3(1.0, 0.0, 0.0));
    vec3 c010 = fetchLutCorner(cMin + vec3(0.0, 1.0, 0.0));
    vec3 c001 = fetchLutCorner(cMin + vec3(0.0, 0.0, 1.0));
    vec3 c110 = fetchLutCorner(cMin + vec3(1.0, 1.0, 0.0));
    vec3 c101 = fetchLutCorner(cMin + vec3(1.0, 0.0, 1.0));
    vec3 c011 = fetchLutCorner(cMin + vec3(0.0, 1.0, 1.0));
    vec3 c111 = fetchLutCorner(cMin + vec3(1.0, 1.0, 1.0));

    vec3 result;
    if (f.r > f.g) {
        if (f.g > f.b) {
            result = c000 + f.r*(c100-c000) + f.g*(c110-c100) + f.b*(c111-c110);
        } else if (f.r > f.b) {
            result = c000 + f.r*(c100-c000) + f.b*(c101-c100) + f.g*(c111-c101);
        } else {
            result = c000 + f.b*(c001-c000) + f.r*(c101-c001) + f.g*(c111-c101);
        }
    } else {
        if (f.b > f.g) {
            result = c000 + f.b*(c001-c000) + f.g*(c011-c001) + f.r*(c111-c011);
        } else if (f.b > f.r) {
            result = c000 + f.g*(c010-c000) + f.b*(c011-c010) + f.r*(c111-c011);
        } else {
            result = c000 + f.g*(c010-c000) + f.r*(c110-c010) + f.b*(c111-c110);
        }
    }
    return result;
}

vec3 sampleLut(vec3 c) {
    return tetrahedralInterpolate(c);
}

void main() {
    vec4 src = texture(inputTex, vUv);
    vec3 graded = sampleLut(src.rgb);
    outColor = vec4(mix(src.rgb, graded, clamp(pc.intensity, 0.0, 1.0)), src.a);
}
