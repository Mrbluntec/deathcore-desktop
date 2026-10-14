#pragma once
#include <vulkan/vulkan.h>

// ESCRITORIO (DeathcoreDesktop): el loader de Vulkan de macOS (MoltenVK) y de
// Windows exporta las funciones 1.2/1.3 directamente, así que el remapeo por
// puntero que necesita el NDK de Android no aplica. Se conserva la rama
// Android intacta para poder comparar/sincronizar con DeathcoreAndroid.
#if defined(__ANDROID__)
#include <vulkan/vulkan_android.h>

// El stub libvulkan del NDK solo exporta ≤1.1. Las funciones 1.2/1.3/ext
// se cargan con vkGetDeviceProcAddr y se remapean por macro.

namespace dcore {

extern PFN_vkCmdPipelineBarrier2 pfnCmdPipelineBarrier2;
extern PFN_vkCmdBeginRendering pfnCmdBeginRendering;
extern PFN_vkCmdEndRendering pfnCmdEndRendering;
extern PFN_vkWaitSemaphores pfnWaitSemaphores;
extern PFN_vkGetSemaphoreCounterValue pfnGetSemaphoreCounterValue;
extern PFN_vkGetAndroidHardwareBufferPropertiesANDROID pfnGetAndroidHardwareBufferProperties;

void loadVulkanFunctions(VkDevice device);

} // namespace dcore

#define vkCmdPipelineBarrier2 dcore::pfnCmdPipelineBarrier2
#define vkCmdBeginRendering dcore::pfnCmdBeginRendering
#define vkCmdEndRendering dcore::pfnCmdEndRendering
#define vkWaitSemaphores dcore::pfnWaitSemaphores
#define vkGetSemaphoreCounterValue dcore::pfnGetSemaphoreCounterValue
#define vkGetAndroidHardwareBufferPropertiesANDROID dcore::pfnGetAndroidHardwareBufferProperties

#else
namespace dcore { inline void loadVulkanFunctions(VkDevice) {} }
#endif
