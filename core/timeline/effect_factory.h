#pragma once
// ESCRITORIO · Fábrica de efectos (interfaz del núcleo).
//
// El núcleo necesita CREAR efectos (al cargar un proyecto o un preajuste)
// pero no sabe qué son: la implementación vive en el lado del dibujo.
//
// Antes, core/resilience/project_io.h/include render/vk/vulkan_context.h y
// llamaba a EffectRegistry::create(name, ctx) — el núcleo dépendía del
// registro de efectos (y, por tanto, de Vulkan). Ahora el núcleo solo conoce
// esta interfaz, y el lado del dibujo instala la suya al arrancar.
//
// Patrón equivalente en EffectCraft: crates/project no conoce crates/render.
#include "effect_node.h"
#include <memory>
#include <string>

namespace dcore {

class EffectFactory {
public:
    virtual ~EffectFactory() = default;
    // Crea un efecto por su nombre de tipo. nullptr si esta versión no lo
    // conoce (el efecto se conserva entonces como UnknownEffect).
    virtual std::unique_ptr<EffectNode> create(const std::string& typeName) = 0;
};

// La fábrica instalada (la del lado del dibujo). nullptr si el núcleo se
// usa sin dibujo: entonces no se pueden crear efectos, y el proyecto se
// carga sin ellos (avisando).
void setEffectFactory(EffectFactory* factory);
EffectFactory* effectFactory();

} // namespace dcore
