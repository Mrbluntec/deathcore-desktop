#pragma once
// ESCRITORIO · Pi, en todas partes.
//
// MSVC no define M_PI salvo que se defina _USE_MATH_DEFINES antes de
// <cmath> (y depende de la versión). Como el núcleo tiene que compilar en
// cualquier plataforma, aquí se asegura: si el compilador no lo da, se
// define.
#include <cmath>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif
