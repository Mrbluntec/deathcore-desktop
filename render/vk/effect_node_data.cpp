// ESCRITORIO (DeathcoreDesktop): mitad de DATOS de EffectNode, separada de
// effect_node.cpp. Nada aquí llama a Vulkan: es lo que la línea de tiempo
// necesita para clonar/serializar efectos, y permite compilar y probar el
// núcleo sin GPU (ver platform/null/effect_gpu_null.cpp y tests/).
// El código es el mismo de DeathcoreAndroid, solo cambió de archivo.
#include "effect_node.h"
#include "../effects/effect_registry.h"

namespace dcore {

std::unordered_map<std::string, EffectNode::GpuProgram>& EffectNode::programCache() {
    static std::unordered_map<std::string, GpuProgram> cache;
    return cache;
}

// No hay nada que liberar aquí: los handles GPU son compartidos (programCache)
// y su ciclo de vida lo gobierna destroySharedPrograms(), no el destructor de
// cada instancia. Antes cada EffectNode destruía su propio pipeline/dsl/sampler
// — correcto cuando eran exclusivos, pero ahora serían punteros compartidos.
EffectNode::~EffectNode() = default;

void EffectNode::addParam(const char* name, Property<float>* p) {
    params_[name] = p;
}

std::unique_ptr<EffectNode> EffectNode::clone() const {
    auto copy = EffectRegistry::create(typeName_, *ctx_);
    if (!copy) return nullptr;
    for (auto& [name, srcParam] : params_) {
        auto it = copy->params_.find(name);
        if (it != copy->params_.end()) it->second->setKeys(srcParam->keys());
    }
    copy->regionStartUs = regionStartUs;
    copy->regionEndUs = regionEndUs;
    copy->regionId = regionId;
    copy->assetPath = assetPath;
    return copy;
}

// ── efecto desconocido ────────────────────────────────────────────────────
UnknownEffect::UnknownEffect(const char* typeName) { setTypeName(typeName ? typeName : "desconocido"); }

Property<float>& UnknownEffect::unknownParam(const std::string& name) {
    auto it = owned_.find(name);
    if (it == owned_.end()) {
        auto p = std::make_unique<Property<float>>(0.f);
        it = owned_.emplace(name, std::move(p)).first;
        addParam(name.c_str(), it->second.get());
    }
    return *it->second;
}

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

} // namespace dcore
