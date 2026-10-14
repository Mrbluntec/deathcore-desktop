#pragma once
#include "gpu_image.h"
#include "timeline_sync.h"
#if defined(__ANDROID__)
#include <android/native_window.h>
#endif
#include <vector>

namespace dcore {

// Swapchain de preview sobre SurfaceView/TextureView.
// present(): blit del target compuesto → imagen swapchain → present.
// framesInFlight = 1 en M2 (scrub); playback introducirá 2.
class PreviewSurface {
public:
#if defined(__ANDROID__)
    bool create(VulkanContext& ctx, ANativeWindow* window);
#else
    // ESCRITORIO: la superficie la crea quien tiene la ventana (GLFW/Qt) y esta
    // clase pasa a ser su dueña. fallbackW/H solo se usan si el sistema no
    // informa el tamaño de la superficie.
    bool create(VulkanContext& ctx, VkSurfaceKHR surface, uint32_t fallbackW, uint32_t fallbackH);
    // Avisar tras un cambio de tamaño de la ventana: se reconstruye en el próximo present().
    void requestRecreate(uint32_t fallbackW, uint32_t fallbackH) { fallbackW_ = fallbackW; fallbackH_ = fallbackH; needsRecreate_ = true; }
#endif
    void destroy();
    bool valid() const { return swap_ != VK_NULL_HANDLE; }

    // espera timeline(waitValue) GPU-side; devuelve false si swapchain obsoleto
    bool present(GpuImage& src, TimelineSync& timeline, uint64_t waitValue);

    uint32_t width() const { return w_; }
    uint32_t height() const { return h_; }

private:
    bool createSwapchain();
    void destroySwapchain();

    VulkanContext* ctx_ = nullptr;
#if defined(__ANDROID__)
    ANativeWindow* window_ = nullptr;
#else
    uint32_t fallbackW_ = 0, fallbackH_ = 0;
#endif
    VkSurfaceKHR surface_ = VK_NULL_HANDLE;
    VkSwapchainKHR swap_ = VK_NULL_HANDLE;
    VkFormat format_ = VK_FORMAT_R8G8B8A8_UNORM;
    uint32_t w_ = 0, h_ = 0;
    std::vector<VkImage> images_;
    std::vector<VkImageView> views_;
    VkSemaphore acquireSem_ = VK_NULL_HANDLE;
    VkFence frameFence_ = VK_NULL_HANDLE;
    // Command buffer persistente (1 frames-in-flight): se aloca una vez y se
    // reutiliza con resetOneShot() tras esperar frameFence_ — evita alocar
    // (y filtrar) un VkCommandBuffer por frame a 60fps.
    VkCommandBuffer cmd_ = VK_NULL_HANDLE;
    // Estabilidad (auditoria, M10-bis): true cuando el ultimo acquire/present
    // devolvio VK_SUBOPTIMAL_KHR. El swapchain se reconstruye al INICIO del
    // siguiente present(), antes de acquire -- ver comentario en present().
    bool needsRecreate_ = false;
};

} // namespace dcore
