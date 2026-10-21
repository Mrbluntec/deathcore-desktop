// ESCRITORIO · Efecto (parte de DATOS): implementación en el núcleo.
//
// Aquí NO hay nada de GPU: solo los parámetros, la ventana de tiempo y la
// copia profunda. La mitad que habla con Vulkan vive en
// render/vk/effect_node.cpp (clase GpuEffectNode).
#include "effect_node.h"
#include "effect_factory.h"
#include <limits>

namespace dcore {

EffectNode::~EffectNode() = default;

void EffectNode::addParam(const char* name, Property<float>* p) {
    params_[name] = p;
}

Property<float>& EffectNode::ownedParam(const std::string& name) {
    auto it = ownedParams_.find(name);
    if (it == ownedParams_.end()) {
        auto p = std::make_unique<Property<float>>(0.f);
        it = ownedParams_.emplace(name, std::move(p)).first;
        addParam(name.c_str(), it->second.get());
    }
    return *it->second;
}

// ── efecto desconocido ────────────────────────────────────────────────────
UnknownEffect::UnknownEffect(const char* typeName) { setTypeName(typeName ? typeName : "desconocido"); }

Property<float>& UnknownEffect::unknownParam(const std::string& name) { return ownedParam(name); }

std::unique_ptr<EffectNode> UnknownEffect::clone() const {
    // No se puede pasar por el registro (este tipo no está en él): se copia
    // a mano. Antes, clone() de un efecto desconocido devolvía nullptr y la
    // línea de tiempo guardaba un nullptr en la cadena: el primer acceso a
    // fx->params() era una desreferencia nula.
    auto copy = std::make_unique<UnknownEffect>(typeName_.c_str());
    for (auto& [name, srcParam] : params_) {
        Property<float>& dst = copy->unknownParam(name);
        dst.setKeys(srcParam->keys());
    }
    copy->regionStartUs = regionStartUs;
    copy->regionEndUs = regionEndUs;
    copy->regionId = regionId;
    copy->assetPath = assetPath;
    return copy;
}

// ── la fábrica de efectos ────────────────────────────────────────────────
namespace {
EffectFactory* g_factory = nullptr;
} // namespace

void setEffectFactory(EffectFactory* factory) { g_factory = factory; }
EffectFactory* effectFactory() { return g_factory; }

} // namespace dcore
