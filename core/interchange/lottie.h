#pragma once
// ESCRITORIO · Exportación a Lottie (https://lottiefiles.github.io).
//
// After Effects NO puede exportar a Lottie (hay plugins de pago, pero no
// viene de serie). Es una de las razones por las que un editor de motion
// graphics moderno trae el formato: el resultado se usa en web, apps y
// mensajes sin pasar por un vídeo.
//
// Alcance (y lo que NO se puede expresar):
//   · capas de texto, de imagen y sólidas;
//   · transformación (posición, ancla, escala, giro, opacidad) con sus
//    keyframes y su curva de easing;
//   · modos de fusión (los 18 que Lottie define);
//   · imágenes embebidas (data URI);
//   · TODO lo que no se pueda expresar se devuelve en `warnings`, en vez de
//     droppearlo en silencio (es el criterio de EffectCraft en
//     crates/lottie: `ExportResult::warnings`).
//
// La forma del documento y las fórmulas de las tangentes bezier son las de
// Lottie v5.7 (la que understand el reproductor de bodymovin/lottie-web).
#include "../timeline/timeline.h"
#include "lottie_shapes.h"
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace dcore::lottie {

struct ExportOptions {
    uint32_t width = 1920;
    uint32_t height = 1080;
    double fps = 30;
    std::string name = "Deathcore Studio";
    // Resuelve los bytes de una imagen para embeberla como data URI. Si no
    // se da, las capas de imagen se avisan y se omiten.
    using ImageResolver = std::function<bool(uint32_t sourceId, std::vector<uint8_t>& png, std::string& extension)>;
    ImageResolver image;
    // Resuelve la geometría de una capa de formas para exportarla como
    // vectores (y no como una imagen rasterizada). Devuelve los GRUPOS del
    // árbol de formas de la capa (cada uno con sus draws — relleno, trazo,
    // degradado, fusión — y sus grupos de debajo ✓), con la geometría en el
    // espacio de la capa. Si no se da (o si la capa no es una forma), la capa
    // se exporta como imagen.
    using ShapeResolver = std::function<bool(const Clip& clip, std::vector<ShapeGroup>& groups)>;
    ShapeResolver shape;
};

struct ExportResult {
    std::string json;                          // el documento Lottie
    std::vector<std::string> warnings;         // lo que no se pudo expresar
    uint32_t layers = 0;                       // capas exportadas
    bool ok() const { return !json.empty(); }
};

// Exporta la línea de tiempo a un documento Lottie.
ExportResult exportTimeline(const Timeline& tl, const ExportOptions& opt);

} // namespace dcore::lottie
