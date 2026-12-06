#pragma once
// ESCRITORIO · Las formas: su geometría y su estilo.
//
// Una forma es un camino con un relleno y un trazo (como en After Effects ✓).
// Aquí solo hay DATOS ✓ (nada de GPU ni de plataforma): quien dibuja los
// convierte en triángulos (core/graphics/path.h ✓) y los rasteriza.
//
// Es el mismo modelo que usan las máscaras (core/timeline/clip.h ✓): el
// NÚCLEO es la fuente de los datos ✓ y el render solo sabe dibujarlos ✓.
//
// Los caminos van en el espacio del LIENZO: píxeles, con el origen en la
// esquina superior izquierda y la Y hacia abajo ✓ (como los de las máscaras ✓).
#include "path.h"
#include <vector>

namespace dcore {

// ── Degradados ────────────────────────────────────────────────────────
// El degradado de una FORMA (el que pinta el editor ✓ y el que lleva a la
// GPU ✓) es ÉSTE ✓: uno solo para el editor y el dibujante ✓, así no puede
// aparecer con dos formas distintas ✓.
//
// El del ARCHIVO de Lottie es otro tipo (el de `core/interchange/lottie_shapes.h`
// ✓: el color va en 0xRRGGBB y el alfa aparte ✓, que es como lo guarda el
// formato ✓); la conversión entre uno y otro está en un solo sitio (la app ✓,
// al exportar ✓, y el importador ✓, al leer).

// El tope de paradas que lleva una forma: la GPU las pasa en el push
// constant del camino (8 × vec4 = los 128 bytes que Vulkan garantiza ✓), así
// que cuatro es lo máximo que TODA máquina admite; el importador y el editor
// acotan al cargar (dcore::GradientStop: core/graphics/shape.h ✓).
constexpr int kMaxGradientStops = 4;

// Una parada de un degradado: la posición (0..1) y el color, en RGBA RECTO
// (quien lo rasteriza lo premultiplica ✓, como todo el compositor ✓).
struct GradientStop {
    float pos = 0.f;                       // 0..1 a lo largo del degradado
    float color[4] = {0.f, 0.f, 0.f, 1.f}; // RGBA recto
};

// Un degradado: lineal (de p0 a p1) o radial (el centro en p0 y el radio en
// la distancia de p0 a p1). Los puntos van en el espacio que toque: el de
// la capa para Lottie, el del lienzo para lo que se dibuja.
//
// El radio del radial se mide como la DISTANCIA p0→p1 (y1 no se usa aparte):
// así el giro y el reflejo del lienzo no lo cambian, y el archivo que
// escribimos (p1 horizontal, a la derecha de p0) también lo leen igual los
// reproductores de Lottie ✓.
struct Gradient {
    enum class Kind { None, Linear, Radial };
    Kind kind = Kind::None;
    float x0 = 0.f, y0 = 0.f;   // el inicio (o el centro del radial ✓)
    float x1 = 0.f, y1 = 0.f;   // el final (o el punto del radio ✓)
    std::vector<GradientStop> stops;   // 1..kMaxGradientStops paradas
};

// Cómo se compone un draw con lo dibujado ANTES en su grupo: encima (el de
// siempre ✓) o borrando lo que había debajo (la resta del booleano del
// grupo ✓). La intersección no está aquí: esa se calcula con la geometría
// antes de dibujar (el recorte ya viene hecho ✓) — ver shape_render.cpp.
enum class DrawMerge {
    Over,   // encima de lo que ya hay (el de siempre ✓)
    Erase,  // BORRA la cobertura que había debajo (la resta ✓)
};

// Una forma, ya con su geometría y su estilo.
struct ShapeDraw {
    // El RELLENO: el camino con área (el de la forma principal). Vacío si la
    // forma no tiene relleno (la línea y la flecha se dibujan solo con su
    // trazo ✓).
    Path fill;
    // El TRAZO: uno o varios caminos (la flecha tiene dos: el cuerpo y la
    // punta ✓). Vacío si la forma no tiene contorno.
    std::vector<Path> strokes;
    // Los colores, en RGBA RECTO (quien los rasteriza los premultiplica ✓,
    // como todo el compositor ✓).
    float fillColor[4] = {0.f, 0.f, 0.f, 0.f};
    float strokeColor[4] = {0.f, 0.f, 0.f, 0.f};
    float strokeWidth = 0.f;    // píxeles del lienzo
    StrokeOptions strokeStyle;
    // El degradado del relleno o del trazo: si su tipo no es None, SUSTITUYE
    // al color plano (los canales RGB del color plano dejan de pintar; el
    // ALFA sigue mandando: un degradado con alfa cero no se dibuja ✓).
    Gradient fillGrad;
    Gradient strokeGrad;
    // Cómo se compone este draw con lo dibujado ANTES en su grupo
    // (DrawMerge::Over por defecto ✓).
    DrawMerge mergeOp = DrawMerge::Over;
};

} // namespace dcore
