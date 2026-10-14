#pragma once
#include "vulkan_context.h"

namespace dcore {

// Pool de descriptors por frame-in-flight: reset por frame, cero frees individuales.
// COMBINED_IMAGE_SAMPLER es el único tipo que usa el motor (inputs de FX/compositor).
class DescriptorPool {
public:
    bool init(VulkanContext& ctx, uint32_t framesInFlight, uint32_t setsPerFrame);
    void destroy();

    // pool del frame actual; reset al comenzar el frame
    void beginFrame(uint32_t fif);
    VkDescriptorSet alloc(VkDescriptorSetLayout layout);

private:
    VulkanContext* ctx_ = nullptr;
    std::vector<VkDescriptorPool> pools_;
    uint32_t fif_ = 0;
};

} // namespace dcore
