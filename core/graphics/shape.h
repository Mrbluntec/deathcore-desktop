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
};

} // namespace dcore
