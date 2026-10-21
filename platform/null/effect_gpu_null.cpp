// ESCRITORIO: "GPU nula" para EffectNode. Sustituye a render/vk/effect_node.cpp
// en los ejecutables que no dibujan nada (pruebas del núcleo): la línea de
// tiempo puede crear, clonar, mover y guardar efectos sin un dispositivo Vulkan.
// NUNCA enlazar este archivo junto con render/vk/effect_node.cpp.
#include "../../render/vk/effect_node.h"
#include "../../render/effects/effect_registry.h"
#include "../../core/timeline/effect_factory.h"
#include <cstdint>

namespace dcore {

bool GpuEffectNode::init(VulkanContext& ctx, const char*, const char*, size_t pushSize,
                         const char* typeName, uint32_t, const char* sharedProgramKey,
                         VkFormat) {
    if (pushSize > kMaxPush) return false;
    ctx_ = &ctx;
    typeName_ = typeName;
    // Programa ficticio: project_io::fromJson y Engine descartan cualquier
    // efecto cuyo isValid() sea false. Aquí no existe pipeline real, así que se
    // marca con un identificador centinela que SOLO sirve para pasar esa
    // comprobación; nadie lo entrega a Vulkan porque apply() no hace nada.
    GpuProgram& prog = programCache()[sharedProgramKey ? sharedProgramKey : typeName_];
    prog.pushSize = pushSize;
    prog.pipeline = (VkPipeline)(uintptr_t)1;
    prog_ = &prog;
    return true;
}

void GpuEffectNode::fallbackCopy(VkCommandBuffer, GpuImage&, GpuImage&) {}

void GpuEffectNode::apply(VkCommandBuffer, GpuImage&, GpuImage&, DescriptorPool&, TimeUs) {}

void GpuEffectNode::destroySharedPrograms(VulkanContext&) { programCache().clear(); }

GpuEffectNode::~GpuEffectNode() = default;

std::unordered_map<std::string, GpuEffectNode::GpuProgram>& GpuEffectNode::programCache() {
    static std::unordered_map<std::string, GpuProgram> cache;
    return cache;
}

std::unique_ptr<EffectNode> GpuEffectNode::clone() const {
    // Sin GPU no hay registro de efectos: el clon es una copia de los DATOS
    // (un nodo genérico con el mismo tipo y los mismos parámetros).
    auto copy = std::make_unique<UnknownEffect>(typeName_.c_str());
    for (auto& [name, srcParam] : params()) {
        Property<float>& dst = copy->unknownParam(name);
        dst.setKeys(srcParam->keys());
    }
    copy->regionStartUs = regionStartUs;
    copy->regionEndUs = regionEndUs;
    copy->regionId = regionId;
    copy->assetPath = assetPath;
    return copy;
}

// La fábrica de efectos para las pruebas del núcleo (y para cualquier
// herramienta de línea de comandos sin GPU): usa el registro —que vive en una
// cabecera— contra el contexto nulo. Así las pruebas del núcleo ejercitan el
// MISMO camino de creación que la aplicación, en vez de crear efectos
// desconocidos.
namespace {
class NullEffectFactory : public EffectFactory {
public:
    explicit NullEffectFactory(VulkanContext& ctx) : ctx_(ctx) {}
    std::unique_ptr<EffectNode> create(const std::string& typeName) override {
        return EffectRegistry::create(typeName, ctx_);
    }
private:
    VulkanContext& ctx_;
};
} // namespace

void installNullEffectFactory(VulkanContext& ctx) {
    static NullEffectFactory factory(ctx);
    setEffectFactory(&factory);
}

} // namespace dcore
