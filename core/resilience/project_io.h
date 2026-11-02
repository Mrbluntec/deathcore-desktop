#pragma once
#include "../timeline/timeline.h"
#include "../serialize/json.h"
#include <string>
#include <memory>

namespace dcore {

// Versión del formato de proyecto (.dcproj).
//   1 · primera versión con "schema" explícito. Los proyectos anteriores a
//       esta versión (sin "schema") se leen como versión 1.
//   2 · la cámara como CAPA (fase B1): pistas de tipo Camera y clips con
//       "cam". La cámara de la línea de tiempo ("camera" ✓) sigue
//       leyéndose igual en la versión 2 — y los proyectos de la versión 1
//       abren idénticos: es la lectura que manda, no una migración. Una
//       versión antigua NO puede leer el 2 (desconoce las pistas de
//       cámara): se rechaza con mensaje claro, como siempre hizo.
constexpr int kProjectSchema = 2;

// Serialización de proyecto completo (tracks de video, clips, keyframes de
// properties, timeMap y fx chain) a JSON propio (ver core/serialize/json.h).
//
// Mapa sourceId → ruta de archivo embebido en el proyecto JSON.
using SourceMap = std::unordered_map<uint32_t, std::string>;

// Serializa el timeline + mapa de fuentes en un solo JSON.
std::string toJson(const Timeline& tl, const SourceMap& sources = {});

// Reconstruye el Timeline a partir de un JSON YA PARSEADO.
//
// Los efectos se crean por la fábrica instalada (core/timeline/
// effect_factory.h): el núcleo no sabe qué son, los crea el lado del dibujo.
// Un efecto que esta versión no conoce se conserva tal cual (UnknownEffect)
// en vez de tirar el proyecto entero.
//
// fromJson devuelve el timeline y llena `sourcesOut` con el mapa
// sourceId→path embebido en el JSON (puede estar vacío si es un proyecto
// anterior que no lo incluía).
std::unique_ptr<Timeline> fromJson(const json::Value& root,
                                   SourceMap* sourcesOut = nullptr);

// Variante string — parsea el texto y delega al anterior.
std::unique_ptr<Timeline> fromJson(const std::string& jsonText,
                                   SourceMap* sourcesOut = nullptr);

} // namespace dcore
