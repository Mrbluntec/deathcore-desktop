#pragma once
#include "vulkan_context.h"

namespace dcore {

// Builder completo de graphics pipeline fullscreen (dynamic rendering, sin render pass).
// blend == nullptr → escritura opaca (FX); blend != nullptr → attachment configurado (compositor).
// useAdvancedBlend: true si `blend->colorBlendOp` es uno de los VK_BLEND_OP_*_EXT
// de VK_EXT_blend_operation_advanced (ver blendAttachment) — encadena
// VkPipelineColorBlendAdvancedStateCreateInfoEXT al color blend state.
// Solo debe pasarse true si VulkanContext::advancedBlendSupported() ya dio
// true (la extensión/feature se habilitó al crear el device).
//
// `depthFormat`: el formato del attachment de PROFUNDIDAD de la validación
// dinámica. UNDEFINED = la validación no tiene attachment de profundidad
// (los efectos). D32_SFLOAT = el compositor, que siempre lleva el z-buffer
// del 3D. `depthTest` activa la prueba de profundidad (y la escritura):
// con ella, un fragmento más lejos que lo ya dibujado se descarta.
VkPipeline buildFullscreenPipeline(
    VulkanContext& ctx,
    const uint32_t* vsSpv, size_t vsSize,
    const uint32_t* fsSpv, size_t fsSize,
    VkPipelineLayout layout,
    VkFormat colorFormat,
    const VkPipelineColorBlendAttachmentState* blend,
    bool useAdvancedBlend = false,
    VkFormat depthFormat = VK_FORMAT_UNDEFINED,
    bool depthTest = false);

// Attachments de blending premultiplicado por modo. Para los 7 modos nuevos
// de Fase T (Overlay..Exclusion, ver BlendMode en clip.h) devuelve un
// colorBlendOp de VK_EXT_blend_operation_advanced y setea *isAdvanced=true —
// el caller (Compositor::programFor) decide si construir ese pipeline así o
// caer a Normal según VulkanContext::advancedBlendSupported().
VkPipelineColorBlendAttachmentState blendAttachment(uint32_t blendMode /*BlendMode*/, bool* isAdvanced = nullptr);

} // namespace dcore
