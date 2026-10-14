#pragma once
#include "vulkan_context.h"

namespace dcore {

// Imagen offscreen con tracking de layout. Propietaria: destroy() libera todo.
class GpuImage {
public:
    GpuImage() = default;
    GpuImage(GpuImage&& o) noexcept { *this = std::move(o); }
    GpuImage& operator=(GpuImage&& o) noexcept;
    GpuImage(const GpuImage&) = delete;
    ~GpuImage() { destroy(); }

    static GpuImage create(VulkanContext& ctx, uint32_t w, uint32_t h,
                           VkFormat fmt, VkImageUsageFlags usage);

    void destroy();

    // sync2: barrera única (correcto antes de micro-optimizar stages)
    void transition(VkCommandBuffer cmd, VkImageLayout to);

    VkImage image = VK_NULL_HANDLE;
    VkImageView view = VK_NULL_HANDLE;
    VkDeviceMemory mem = VK_NULL_HANDLE;
    uint32_t width = 0, height = 0;
    VkFormat format = VK_FORMAT_UNDEFINED;
    VkImageLayout layout = VK_IMAGE_LAYOUT_UNDEFINED;

private:
    VulkanContext* ctx_ = nullptr;
};

} // namespace dcore
