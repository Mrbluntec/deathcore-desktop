#pragma once
#include "vulkan_context.h"

namespace dcore {

// ¿El formato es de profundidad? El z-buffer del 3D usa D32_SFLOAT: su vista
// y sus barreras van con el aspecto de PROFUNDIDAD, no de color.
inline bool isDepthFormat(VkFormat f) {
    switch (f) {
        case VK_FORMAT_D16_UNORM:
        case VK_FORMAT_D32_SFLOAT:
        case VK_FORMAT_D24_UNORM_S8_UINT:
        case VK_FORMAT_D32_SFLOAT_S8_UINT:
        case VK_FORMAT_S8_UINT:
            return true;
        default:
            return false;
    }
}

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

    // El aspecto de la vista y de las barreras: color, o profundidad si la
    // imagen es un z-buffer.
    VkImageAspectFlags aspect() const {
        return isDepthFormat(format) ? VK_IMAGE_ASPECT_DEPTH_BIT : VK_IMAGE_ASPECT_COLOR_BIT;
    }

private:
    VulkanContext* ctx_ = nullptr;
};

} // namespace dcore
