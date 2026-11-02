#pragma once
// ESCRITORIO · Formas vectoriales de Lottie.
//
// Una capa de Lottie con formas ("shapes") es un árbol: grupos (gr) que
// contienen trazados (sh), rectángulos (rc), elipses (el), rellenos (fl),
// trazos (st) y transformadas (tr).
//
// Aquí se convierte ese árbol en una lista de operaciones de dibujo (rellenar
// o contornar un trazado), con las transformadas de los grupos YA aplicadas.
// Quien dibuja (la aplicación, con QPainter) solo tiene que recorrer la lista.
//
// Alcance: se implementan grupos, rectángulos, elipses, trazados, rellenos,
// trazos y transformadas. Los operadores avanzados (recorte de trazados,
// repetidores, fusión de caminos, esquinas redondeadas) NO se.calcifican
// todavía: se avisa y la forma se dibuja sin ellos.
#include "../serialize/json.h"
#include <cstdint>
#include <string>
#include <vector>

namespace dcore::lottie {

// Un punto de un trazado, con sus tangentes (bezier).
struct ShapeVertex {
    float x = 0, y = 0;          // el punto
    float inX = 0, inY = 0;      // tangente de entrada (relativa)
    float outX = 0, outY = 0;    // tangente de salida (relativa)
    bool closed = false;
};

// Un trazado ya en coordenadas de la capa.
struct ShapePath {
    std::vector<ShapeVertex> vertices;
};

// Una parada de un degradado: la posición (0..1), el color y su alfa.
// El color de Lottie no lleva alfa (0xRRGGBB ✓): el va APARTE, en la cola
// empaquetada de opacidad "pos, alfa, pos, alfa…" que sigue a las paradas
// de color en el mismo array (el exportador la escribe si alguna parada
// lleva alfa ✓; los archivos sin esa cola, alfa 1 ✓).
struct GradientStop {
    float pos = 0.f;
    uint32_t color = 0x000000;   // 0xRRGGBB
    float alpha = 1.f;           // el alfa de la parada (0..1)
};

// Un degradado: el tipo (lineal o radial) y sus puntos (en el espacio de la
// capa). El relleno y el trazo de Lottie pueden usar un degradado en vez de
// un color plano.
struct Gradient {
    enum class Kind { Linear, Radial };
    Kind kind = Kind::Linear;
    std::vector<GradientStop> stops;
    float x0 = 0, y0 = 0;   // el punto de inicio (o el centro, si es radial)
    float x1 = 0, y1 = 0;   // el punto final (o el radio, si es radial)
    float opacity = 1.f;
};

// Una operación de dibujo.
struct ShapeDraw {
    enum class Kind { Fill, Stroke, GradientFill, GradientStroke, Merge };
    Kind kind = Kind::Fill;
    ShapePath path;
    uint32_t color = 0x000000;   // 0xRRGGBB
    float opacity = 1.f;          // 0..1
    float strokeWidth = 1.f;      // solo para Stroke
    Gradient gradient;            // solo para los degradados
    // La fusión de caminos ("mm"): el resultado es la operación booleana
    // entre los operandos. Las operaciones booleanas de verdad las hace
    // quien dibuja (el núcleo no sabe de geometría), así que aquí solo se
    // llevan los operandos y la operación.
    enum class MergeOp { Add, Subtract, Intersect, Exclude };
    MergeOp mergeOp = MergeOp::Add;
    std::vector<ShapePath> operands;
    bool hasFill = false, hasStroke = false;   // el resultado se rellena y/o se contorna
    uint32_t fillColor = 0, strokeColor = 0;   // solo para Merge
    float fillOpacity = 1.f, strokeOpacity = 1.f;
    bool hasGradient = false;                  // el relleno es un degradado
    // El recorte de trazados (el "tm" del grupo): solo lo usa el exportador.
    bool hasTrim = false;
    double trimStart = 0, trimEnd = 100, trimOffsetDeg = 0;
};

// El resultado de convertir un árbol de formas.
struct ShapeSet {
    std::vector<ShapeDraw> draws;
    bool hasUnsupported = false;   // había operadores que no se implementan
    std::string unsupportedName;  // cuál fue (para avisar)
};

// Un GRUPO del árbol de formas PARA EXPORTAR (lo contrario del ShapeSet
// plano del importador ✓): los draws del propio grupo y los grupos de
// DEBAJO (los que quedan ENCIMA en el lienzo ✓). Así el árbol de la forma —
// el recorte y la fusión de CADA grupo ✓ — viaja sin aplanarse ✓.
struct ShapeGroup {
    std::vector<ShapeDraw> draws;      // lo que este grupo dibuja
    std::vector<ShapeGroup> children;  // los grupos de debajo (encima, al dibujar ✓)
};

// Convierte el array "shapes" de una capa de Lottie.
// La posición de la capa (su "ks") NO se aplica aquí: la aplica quien llama
// (la importación, que ya compone la transformada de la capa).
ShapeSet parseShapes(const json::Value& shapesArray);

} // namespace dcore::lottie
