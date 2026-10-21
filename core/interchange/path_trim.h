#pragma once
// ESCRITORIO · Recorte de trazados por longitud de arco.
//
// Es el modificador "tm" de Lottie (el "escribir en" de After Effects):
// acorta o alarga el trazo de un trazado. Funciona en PORCENTAJES de la
// longitud del trazado, con un desplazamiento en GRADOS (el rango de corte
// gira alrededor del trazado).
//
// Para hacerlo bien hay que medir el trazado: el porcentaje va sobre la
// longitud real (la de la curva, no la de la polilínea de control), así que
// aquí se aplana cada segmento de Bézier para medirlo y se corta la curva
// en el punto exacto (De Casteljau) en vez de recortar la polilínea.
#include "lottie_shapes.h"
#include <vector>

namespace dcore::lottie {

// La longitud de un trazado (la de la curva, con sus tangentes).
double pathLength(const ShapePath& path);

// Recorta un trazado: deja visible el tramo que va del `startPct`% al
// `endPct`% de la longitud, desplazado `offsetDeg` grados alrededor del
// trazado (el desplazamiento va en grados, como en Lottie).
//
// Devuelve los trozos resultantes: uno normalmente, y DOS si el rango da la
// vuelta (por ejemplo, del 80% al 20% con desplazamiento 0).
std::vector<ShapePath> trimPath(const ShapePath& path, double startPct, double endPct, double offsetDeg);

} // namespace dcore::lottie
