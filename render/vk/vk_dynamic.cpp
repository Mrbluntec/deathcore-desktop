#if defined(__ANDROID__)
#include "vk_dynamic.h"

namespace dcore {

PFN_vkCmdPipelineBarrier2 pfnCmdPipelineBarrier2 = nullptr;
PFN_vkCmdBeginRendering pfnCmdBeginRendering = nullptr;
PFN_vkCmdEndRendering pfnCmdEndRendering = nullptr;
PFN_vkWaitSemaphores pfnWaitSemaphores = nullptr;
PFN_vkGetSemaphoreCounterValue pfnGetSemaphoreCounterValue = nullptr;
PFN_vkGetAndroidHardwareBufferPropertiesANDROID pfnGetAndroidHardwareBufferProperties = nullptr;

void loadVulkanFunctions(VkDevice device) {
    pfnCmdPipelineBarrier2 = (PFN_vkCmdPipelineBarrier2)
        vkGetDeviceProcAddr(device, "vkCmdPipelineBarrier2");
    pfnCmdBeginRendering = (PFN_vkCmdBeginRendering)
        vkGetDeviceProcAddr(device, "vkCmdBeginRendering");
    pfnCmdEndRendering = (PFN_vkCmdEndRendering)
        vkGetDeviceProcAddr(device, "vkCmdEndRendering");
    pfnWaitSemaphores = (PFN_vkWaitSemaphores)
        vkGetDeviceProcAddr(device, "vkWaitSemaphores");
    pfnGetSemaphoreCounterValue = (PFN_vkGetSemaphoreCounterValue)
        vkGetDeviceProcAddr(device, "vkGetSemaphoreCounterValue");
    pfnGetAndroidHardwareBufferProperties = (PFN_vkGetAndroidHardwareBufferPropertiesANDROID)
        vkGetDeviceProcAddr(device, "vkGetAndroidHardwareBufferPropertiesANDROID");
}

} // namespace dcore

#endif // __ANDROID__
