#pragma once
#include "../vk/effect_node.h"
#include <algorithm>
#include <functional>
#include <vector>
#include <string>
#include <unordered_map>

namespace dcore {

// Catálogo: nombre → factory. clone() de EffectNode lo usa por typeName.
class EffectRegistry {
public:
    // Los nodos que crea el catálogo llevan la parte de GPU (pipeline,
    // descriptor sets): el núcleo solo los ve como EffectNode.
    using Factory = std::function<std::unique_ptr<GpuEffectNode>(VulkanContext&)>;

    static void reg(const std::string& name, Factory f) {
        factories()[name] = std::move(f);
    }
    static std::unique_ptr<GpuEffectNode> create(const std::string& name, VulkanContext& ctx) {
        auto it = factories().find(name);
        return it == factories().end() ? nullptr : it->second(ctx);
    }

    // ESCRITORIO: nombres registrados, en orden alfabético (listados y pruebas).
    static std::vector<std::string> names() {
        std::vector<std::string> out;
        for (auto& kv : factories()) out.push_back(kv.first);
        std::sort(out.begin(), out.end());
        return out;
    }

private:
    static std::unordered_map<std::string, Factory>& factories() {
        static std::unordered_map<std::string, Factory> f;
        return f;
    }
};

// Registra el catálogo completo (catalog.cpp). Requiere AAssetManager cargado.
void registerCatalog(VulkanContext& ctx);

// La fábrica que el núcleo usa para crear efectos sin saber de Vulkan:
// traduce el nombre de tipo al efecto con GPU correspondiente.
void installEffectFactory(VulkanContext& ctx);

} // namespace dcore
