// ESCRITORIO: "GPU nula" para EffectNode. Sustituye a render/vk/effect_node.cpp
// en los ejecutables que no dibujan nada (pruebas del núcleo): la línea de
// tiempo puede crear, clonar, mover y guardar efectos sin un dispositivo Vulkan.
// NUNCA enlazar este archivo junto con render/vk/effect_node.cpp.
#include "../../render/vk/effect_node.h"
#include <cstdint>

namespace dcore {

bool EffectNode::init(VulkanContext& ctx, const char*, const char*, size_t pushSize,
                      const char* typeName, uint32_t, const char* sharedProgramKey) {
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

void EffectNode::fallbackCopy(VkCommandBuffer, GpuImage&, GpuImage&) {}

void EffectNode::apply(VkCommandBuffer, GpuImage&, GpuImage&, DescriptorPool&, TimeUs) {}

void EffectNode::destroySharedPrograms(VulkanContext&) { programCache().clear(); }

} // namespace dcore
