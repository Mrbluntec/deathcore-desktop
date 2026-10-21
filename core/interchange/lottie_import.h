#pragma once
// ESCRITORIO · Importación de Lottie.
//
// La otra mitad de la exportación (core/interchange/lottie.h): abrir una
// animación Lottie hecha en otro sitio (After Effects con plugins, LottieFiles,
// Figma, Illustrator, Cavalry…) como una composición de Deathcore Studio.
//
// Alcance, según lo que nuestro modelo de datos puede representar:
//   · capas de texto (ty 5) → clips de texto con su contenido;
//   · capas de imagen (ty 2) → clips de imagen (el asset embebido se escribe
//     a disco y se registra como medio);
//   · transformación: posición, ancla, escala, giro y opacidad, con sus
//     keyframes y su curva (la bezier de Lottie se traduce a nuestros modos
//     de interpolación);
//   · lo que no se puede expresar (capas sólidas, formas, matte, efectos) se
//     AVISA, en vez de droppearse en silencio.
#include "../timeline/timeline.h"
#include "lottie_shapes.h"
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace dcore::lottie {

struct ImportOptions {
    // Dónde se escriben los assets embebidos (normalmente, junto al
    // proyecto). Si está vacío, no se escriben y las capas de imagen se
    // avisan.
    std::string assetDir;
    // Registra un archivo como medio del proyecto y devuelve su id (0 si no
    // se pudo). Si no se da, las capas de imagen se avisan y se omiten.
    std::function<uint32_t(const std::string& path)> registerSource;
    // Crea el medio de una capa SÓLIDA (un rectángulo de color, que Lottie
    // usa mucho) y devuelve su id. Si no se da, las sólidas se avisan y se
    // omiten.
    std::function<uint32_t(uint32_t r, uint32_t g, uint32_t b, uint32_t w, uint32_t h)> makeSolid;
    // Dibuja las FORMAS VECTORIALES de una capa y devuelve el id del medio
    // creado. Si no se da, las formas se avisan y se omiten.
    using ShapeRenderer = std::function<uint32_t(const ShapeSet&, uint32_t w, uint32_t h)>;
    ShapeRenderer makeShape;
};

struct ImportResult {
    std::unique_ptr<Timeline> timeline;
    std::vector<std::string> warnings;
    uint32_t width = 0, height = 0;
    double fps = 30;
    TimeUs durationUs = 0;
    uint32_t layers = 0;
    bool ok() const { return timeline != nullptr; }
};

// Importa un documento Lottie (JSON) a una línea de tiempo.
ImportResult importLottie(const std::string& jsonText, const ImportOptions& opt);

} // namespace dcore::lottie
