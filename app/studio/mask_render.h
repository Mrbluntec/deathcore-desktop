#pragma once
// ESCRITORIO · Rasterizado de las máscaras vectoriales de una capa.
//
// Una máscara es un camino Bézier en el espacio de la capa (el origen, el
// centro del lienzo ✓). Aquí se dibuja a una imagen: blanco dentro de la
// máscara ✓, con el difuminado (feather ✓), el engorde (expansion ✓) y la
// opacidad ✓.
//
// La imagen sale premultiplicada ✓ (como las demás del compositor ✓) y en
// el canal ALFA va el valor de la máscara ✓: el shader de máscara lo lee
// de ahí ✓.
#include "../../core/graphics/path.h"
#include <cstdint>
#include <vector>

namespace dcore::studio {

// El rectángulo de la máscara por defecto: la mitad del lienzo, centrada ✓
// (es lo que hace After Effects al crear una máscara ✓).
dcore::Path defaultMaskPath(int canvasW, int canvasH);

// Dibuja la máscara en `rgba` (w*h*4 bytes, premultiplicado ✓).
// Devuelve false si no hay nada que dibujar ✓.
bool renderMask(const dcore::Path& path, int w, int h, float featherPx, float expansionPx,
                float opacity, bool inverted, uint8_t* rgba);

} // namespace dcore::studio
