#pragma once
#include "../timeline/timeline.h"
#include "../serialize/json.h"
#include "../../render/vk/vulkan_context.h"
#include <string>
#include <memory>

namespace dcore {

// Versión del formato de proyecto (.dcproj).
//   1 · primera versión con "schema" explícito. Los proyectos anteriores a
//       esta versión (sin "schema") se leen como versión 1.
constexpr int kProjectSchema = 1;

// Serialización de proyecto completo (tracks de video, clips, keyframes de
// properties, timeMap y fx chain) a JSON propio (ver core/serialize/json.h).
//
// Mapa sourceId → ruta de archivo embebido en el proyecto JSON.
using SourceMap = std::unordered_map<uint32_t, std::string>;

// Serializa el timeline + mapa de fuentes en un solo JSON.
std::string toJson(const Timeline& tl, const SourceMap& sources = {});

// Reconstruye el Timeline a partir de un JSON YA PARSEADO. Es la ÚNICA parte
// de la carga de proyecto que toca la GPU (EffectRegistry::create instancia
// pipelines, aunque gracias al cache por-tipo el caso común es una consulta
// barata). Por eso debe correr en el engine thread — ver Engine::loadProject,
// que hace el parseo (I/O + json::parse, CPU puro) en un hilo de fondo y solo
// postea esta llamada. Lanza std::runtime_error si referencia un efecto no
// registrado.
// fromJson devuelve el timeline y llena `sourcesOut` con el mapa
// sourceId→path embebido en el JSON (puede estar vacío si es un proyecto
// anterior que no lo incluía).
std::unique_ptr<Timeline> fromJson(const json::Value& root, VulkanContext& ctx,
                                   SourceMap* sourcesOut = nullptr);

// Variante string — parsea el texto y delega al anterior.
std::unique_ptr<Timeline> fromJson(const std::string& jsonText, VulkanContext& ctx,
                                   SourceMap* sourcesOut = nullptr);

} // namespace dcore
