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

// Una operación de dibujo.
struct ShapeDraw {
    enum class Kind { Fill, Stroke };
    Kind kind = Kind::Fill;
    ShapePath path;
    uint32_t color = 0x000000;   // 0xRRGGBB
    float opacity = 1.f;          // 0..1
    float strokeWidth = 1.f;      // solo para Stroke
};

// El resultado de convertir un árbol de formas.
struct ShapeSet {
    std::vector<ShapeDraw> draws;
    bool hasUnsupported = false;   // había operadores que no se implementan
    std::string unsupportedName;  // cuál fue (para avisar)
};

// Convierte el array "shapes" de una capa de Lottie.
// La posición de la capa (su "ks") NO se aplica aquí: la aplica quien llama
// (la importación, que ya compone la transformada de la capa).
ShapeSet parseShapes(const json::Value& shapesArray);

} // namespace dcore::lottie
