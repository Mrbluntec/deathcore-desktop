// ESCRITORIO · Exportación a FCPXML 1.10 (https://developer.apple.com/fcpxml/).
//
// FCPXML es el formato de intercambio con Resolve y Premiere: una línea de
// tiempo en XML con los clips, sus tiempos y sus transformaciones. Es la
// vía para abrir un montaje de Deathcore en otro editor sin reconstruirlo.
//
// Alcance (y lo que NO se puede expresar):
//   · la secuencia, sus pistas y sus clips con sus tiempos;
//   · la transformación de cada clip (posición, escala, giro) y su opacidad;
//   · los archivos de medios con su ruta y sus metadatos;
//   · TODO lo que FCPXML no tenga equivalente (los efectos propios, las
//     máscaras, el 3D) se devuelve en `warnings`, en vez de droppearlo en
//     silencio.
//
// Cómo se expresa una línea de tiempo con varias pistas (esto no es
// obvious y conviene no olvidarlo): FCPXML 1.10 NO tiene pistas. Su esquema
// (`sequence (note?, spine, metadata?)`) admite una sola línea de tiempo por
// secuencia; las pistas de más encima y las de audio son LÍNEAS DE TIEMPO
// ANCLADAS —un `<spine lane="n">` anidado dentro del clip de la línea
// principal que las cubre— con lane > 0 para el vídeo de encima y lane < 0
// para el audio de debajo. El desplazamiento de un hijo anclado es local a
// su padre, que es el "ancla".
//
// Qué se ha COMPROBADO y qué no:
//   · comprobado: el documento está bien formado (las pruebas lo parsean con
//     un lector de XML propio, sin dependencias), los tiempos y las rutas
//     son los del montaje, y la cadencia sale como racional exacto
//     ("1/30s", "1001/30000s" en NTSC);
//   · NO comprobado: que DaVinci Resolve y Premiere importen el fichero sin
//     quejas. Nadie ha abierto todavía un .fcpxml en ellos: la validación
//     contra esas aplicaciones está pendiente.
#pragma once
#include "../timeline/timeline.h"
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace dcore::fcpxml {

struct ExportOptions {
    uint32_t width = 1920;
    uint32_t height = 1080;
    double fps = 30;
    std::string name = "Deathcore Studio";
    // Resuelve la ruta en disco de un medio de la biblioteca. Si no se da (o
    // si el medio no está en disco), los clips de video se avisan y se
    // omiten. OJO: de la ruta sólo se deduce el TRAMO USADO del medio (el
    // mayor in-point + duración de los clips que lo usan), no su duración
    // real: el núcleo no abre el fichero.
    using SourceResolver = std::function<bool(uint32_t sourceId, std::string &path)>;
    SourceResolver source;
};

struct ExportResult {
    std::string xml;                   // el documento FCPXML
    std::vector<std::string> warnings; // lo que no se pudo expresar
    uint32_t clips = 0;                // clips exportados
    bool ok() const { return !xml.empty(); }
};

// Exporta la línea de tiempo a un documento FCPXML.
ExportResult exportTimeline(const Timeline &tl, const ExportOptions &opts);

} // namespace dcore::fcpxml
