#include "preview_surface.h"

#include <android/log.h>

#define LOGW(...) __android_log_print(ANDROID_LOG_WARN, "DeathCore", __VA_ARGS__)

namespace dcore {

#if defined(__ANDROID__)
bool PreviewSurface::create(VulkanContext& ctx, ANativeWindow* window) {
    ctx_ = &ctx;
    window_ = window;

    VkAndroidSurfaceCreateInfoKHR sci{VK_STRUCTURE_TYPE_ANDROID_SURFACE_CREATE_INFO_KHR};
    sci.window = window;
    if (vkCreateAndroidSurfaceKHR(ctx.instance(), &sci, nullptr, &surface_) != VK_SUCCESS)
        return false;
#else
bool PreviewSurface::create(VulkanContext& ctx, VkSurfaceKHR surface, uint32_t fallbackW, uint32_t fallbackH) {
    ctx_ = &ctx;
    surface_ = surface;
    fallbackW_ = fallbackW; fallbackH_ = fallbackH;
    VkBool32 canPresent = VK_FALSE;
    vkGetPhysicalDeviceSurfaceSupportKHR(ctx.gpu(), ctx.gfxFamily(), surface_, &canPresent);
    if (!canPresent) { LOGW("PreviewSurface: la cola gráfica no puede presentar en esta superficie"); return false; }
    // Android garantiza RGBA8; en escritorio se elige entre lo que ofrezca la
    // superficie (macOS suele dar BGRA8). El blit de present() convierte.
    {
        uint32_t n = 0;
        vkGetPhysicalDeviceSurfaceFormatsKHR(ctx.gpu(), surface_, &n, nullptr);
        std::vector<VkSurfaceFormatKHR> fmts(n);
        vkGetPhysicalDeviceSurfaceFormatsKHR(ctx.gpu(), surface_, &n, fmts.data());
        VkFormat chosen = VK_FORMAT_UNDEFINED;
        for (VkFormat want : {VK_FORMAT_R8G8B8A8_UNORM, VK_FORMAT_B8G8R8A8_UNORM}) {
            for (auto& f : fmts)
                if (f.format == want && f.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR) { chosen = want; break; }
            if (chosen != VK_FORMAT_UNDEFINED) break;
        }
        if (chosen == VK_FORMAT_UNDEFINED) { LOGW("PreviewSurface: sin formato RGBA8/BGRA8 en la superficie"); return false; }
        format_ = chosen;
    }
#endif

    VkSemaphoreCreateInfo semCi{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
    vkCreateSemaphore(ctx.device(), &semCi, nullptr, &acquireSem_);
    VkFenceCreateInfo fci{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
    fci.flags = VK_FENCE_CREATE_SIGNALED_BIT;
    vkCreateFence(ctx.device(), &fci, nullptr, &frameFence_);
    cmd_ = ctx.beginOneShot(); // se reutiliza vía resetOneShot() en cada present

    return createSwapchain();
}

bool PreviewSurface::createSwapchain() {
    VkSurfaceCapabilitiesKHR caps;
    vkGetPhysicalDeviceSurfaceCapabilitiesKHR(ctx_->gpu(), surface_, &caps);
    w_ = caps.currentExtent.width;
    h_ = caps.currentExtent.height;
#if !defined(__ANDROID__)
    if (w_ == UINT32_MAX || h_ == UINT32_MAX) { // el sistema deja elegir: usar el tamaño de la ventana
        w_ = fallbackW_ < caps.minImageExtent.width ? caps.minImageExtent.width
           : fallbackW_ > caps.maxImageExtent.width ? caps.maxImageExtent.width : fallbackW_;
        h_ = fallbackH_ < caps.minImageExtent.height ? caps.minImageExtent.height
           : fallbackH_ > caps.maxImageExtent.height ? caps.maxImageExtent.height : fallbackH_;
    }
#endif
    if (w_ == 0 || h_ == 0) return false;

    // RGBA8 + FIFO: garantizado por spec en Android
    VkSwapchainCreateInfoKHR ci{VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR};
    ci.surface = surface_;
    ci.minImageCount = caps.minImageCount < 2 ? 2 : caps.minImageCount;
    ci.imageFormat = format_;
    ci.imageColorSpace = VK_COLOR_SPACE_SRGB_NONLINEAR_KHR;
    ci.imageExtent = {w_, h_};
    ci.imageArrayLayers = 1;
    ci.imageUsage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
    ci.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
    // preTransform: IDENTITY si la surface lo soporta — patrón estándar NDK.
    // La app dibuja SIEMPRE en el espacio de pantalla (el blit de present()
    // es 1:1 sin compensación de rotación); SurfaceFlinger compone tal cual.
    // Con currentTransform (ROTATE_90/270 según el sensor del device) la app
    // debería rotar el contenido en el render — no lo hace, y el compositor
    // entrega el frame rotado/volteado ("el preview se voltea" al cambiar la
    // orientación). IDENTITY elimina la diferencia; el re-create por
    // OUT_OF_DATE sigue funcionando igual.
    ci.preTransform =
        (caps.supportedTransforms & VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR) != 0
            ? VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR
            : caps.currentTransform;
    ci.compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
    ci.presentMode = VK_PRESENT_MODE_FIFO_KHR;
    ci.clipped = VK_TRUE;
    if (vkCreateSwapchainKHR(ctx_->device(), &ci, nullptr, &swap_) != VK_SUCCESS)
        return false;

    uint32_t n = 0;
    vkGetSwapchainImagesKHR(ctx_->device(), swap_, &n, nullptr);
    images_.resize(n);
    vkGetSwapchainImagesKHR(ctx_->device(), swap_, &n, images_.data());
    views_.resize(n);
    for (uint32_t i = 0; i < n; ++i) {
        VkImageViewCreateInfo vci{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        vci.image = images_[i];
        vci.viewType = VK_IMAGE_VIEW_TYPE_2D;
        vci.format = format_;
        vci.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        vkCreateImageView(ctx_->device(), &vci, nullptr, &views_[i]);
    }
    return true;
}

bool PreviewSurface::present(GpuImage& src, TimelineSync& timeline, uint64_t waitValue) {
    if (!swap_) return false;
    // M10-bis (auditoria, mismo hallazgo que DeathCore Play): antes solo
    // VK_ERROR_OUT_OF_DATE_KHR reconstruia el swapchain; VK_SUBOPTIMAL_KHR
    // (surface valida pero con parametros ya no optimos -- rotacion,
    // resize parcial) se toleraba para siempre sin nunca recrear. La imagen
    // suboptima de ESTE frame sigue siendo presentable por spec, asi que se
    // termina de dibujar/presentar normalmente y se reconstruye el swapchain
    // recien al INICIO del siguiente present() (needsRecreate_), antes de
    // acquire -- evita descartar el work de este frame o recrear con un
    // frame en pleno submit.
    // Timeout de presentación (antes UINT64_MAX): si el compositor/gfxstream no
    // consume, la espera infinita congelaba el hilo UI completo ("app se quedó
    // congelada" en emulador). 500ms: en hardware real el fence del present
    // anterior se señala en ≤1 frame de vsync; expirar solo ocurre en un
    // compositor atascado → saltar el frame y seguir.
    VkResult fw = vkWaitForFences(ctx_->device(), 1, &frameFence_, VK_TRUE, 500'000'000);
    if (fw != VK_SUCCESS) {
        LOGW("PreviewSurface: fence del present anterior no se señaló (0x%x) — frame saltado", fw);
        return false;
    }
    // FIX (auditoría 2026-09-06): destroySwapchain() corría ANTES del
    // vkWaitForFences y podía destruir imágenes con el present/blit del
    // frame anterior aún en vuelo (kFramesInFlight). Ahora se recrea
    // después de confirmar que no hay work pendiente — sigue siendo
    // "al inicio del siguiente present, antes de acquire".
    if (needsRecreate_) {
        needsRecreate_ = false;
        destroySwapchain();
        if (!createSwapchain()) return false;
    }
    // M10 (auditoría): el reset se hacía ACÁ, antes del acquire. Si el
    // acquire fallaba más abajo (return false), el fence quedaba reseteado
    // sin ningún submit pendiente que lo volviera a señalar — el próximo
    // present() bloqueaba los 500ms completos de vkWaitForFences y volvía a
    // fallar, para siempre (congelamiento permanente del preview no
    // auto-recuperable). El reset se movió justo antes del vkQueueSubmit
    // que sí lo señala, en el único camino donde llegamos con un acquire
    // exitoso.

    uint32_t idx;
    VkResult acq = VK_TIMEOUT;
    for (int tries = 0; tries < 20 && acq == VK_TIMEOUT; ++tries) {
        acq = vkAcquireNextImageKHR(ctx_->device(), swap_, 25'000'000, // 25ms
                                    acquireSem_, VK_NULL_HANDLE, &idx);
    }
    if (acq == VK_ERROR_OUT_OF_DATE_KHR) { // resize: recrear y reintentar una vez
        destroySwapchain();
        if (!createSwapchain()) return false;
        acq = vkAcquireNextImageKHR(ctx_->device(), swap_, 500'000'000,
                                    acquireSem_, VK_NULL_HANDLE, &idx);
    }
    if (acq != VK_SUCCESS && acq != VK_SUBOPTIMAL_KHR) {
        LOGW("PreviewSurface: acquire expiró (0x%x) — frame saltado", acq);
        return false;
    }
    if (acq == VK_SUBOPTIMAL_KHR) needsRecreate_ = true; // reconstruir al INICIO del proximo present()

    // Reutilización segura: el fence se esperó al inicio; la GPU ya terminó
    // el uso anterior de cmd_ → reset sin UB y sin allocación por frame.
    // Reset diferido hasta acá: acquire ya tuvo éxito, así que el submit de
    // abajo va a volver a señalar frameFence_ sí o sí (ver comentario más
    // arriba, M10).
    vkResetFences(ctx_->device(), 1, &frameFence_);

    ctx_->resetOneShot(cmd_);
    VkCommandBuffer cmd = cmd_;

    src.transition(cmd, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);

    VkImageMemoryBarrier2 b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2};
    b.srcStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
    b.dstStageMask = VK_PIPELINE_STAGE_2_BLIT_BIT;
    b.dstAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
    b.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    b.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    b.image = images_[idx];
    b.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    VkDependencyInfo dep{VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
    dep.imageMemoryBarrierCount = 1;
    dep.pImageMemoryBarriers = &b;
    vkCmdPipelineBarrier2(cmd, &dep);

    VkImageBlit blit{};
    blit.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    blit.dstSubresource = blit.srcSubresource;
    blit.srcOffsets[1] = {int32_t(src.width), int32_t(src.height), 1};
    blit.dstOffsets[1] = {int32_t(w_), int32_t(h_), 1};
    vkCmdBlitImage(cmd, src.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                   images_[idx], VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                   1, &blit, VK_FILTER_LINEAR);

    b.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    b.newLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
    b.srcStageMask = VK_PIPELINE_STAGE_2_BLIT_BIT;
    b.srcAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
    b.dstStageMask = VK_PIPELINE_STAGE_2_NONE;
    b.dstAccessMask = 0;
    vkCmdPipelineBarrier2(cmd, &dep);

    vkEndCommandBuffer(cmd);

    // wait: acquireSem (binario) + timeline (valor del frame renderizado)
    VkSemaphore waitSems[] = {acquireSem_, timeline.sem()};
    uint64_t waitVals[] = {0, waitValue}; // binario ignora valor
    VkPipelineStageFlags stages[] = {VK_PIPELINE_STAGE_TRANSFER_BIT,
                                     VK_PIPELINE_STAGE_TRANSFER_BIT};
    VkTimelineSemaphoreSubmitInfo ts{VK_STRUCTURE_TYPE_TIMELINE_SEMAPHORE_SUBMIT_INFO};
    ts.waitSemaphoreValueCount = 2;
    ts.pWaitSemaphoreValues = waitVals;
    VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO, &ts};
    si.waitSemaphoreCount = 2;
    si.pWaitSemaphores = waitSems;
    si.pWaitDstStageMask = stages;
    si.commandBufferCount = 1;
    si.pCommandBuffers = &cmd;
    // El envío y el present comparten cerrojo con los demás hilos de dibujo
    // (mismo device, misma cola — externo-sincronizadas).
    const auto envio = ctx_->submitLock();
    bool submitOk = ctx_->checkResult(vkQueueSubmit(ctx_->gfxQueue(), 1, &si, frameFence_), "PreviewSurface::present/vkQueueSubmit");
    if (!submitOk) {
        // FIX CONGELAMIENTO PERMANENTE SI EL SUBMIT FALLA (auditoría 2026-09-08):
        // el resultado de vkQueueSubmit se descartaba. frameFence_ ya fue
        // reseteado más arriba (ver comentario M10 -- "el reset se movió justo
        // antes del vkQueueSubmit que sí lo señala") bajo la premisa de que
        // ESTE submit siempre lo vuelve a señalizar. Si el submit falla (por
        // cualquier motivo que no sea device-lost -- out-of-memory transitorio,
        // etc.), el código seguía de largo hacia vkQueuePresentKHR sobre una
        // imagen cuyo blit nunca corrió, y frameFence_ quedaba sin NADIE que lo
        // señalizara: el vkWaitForFences(500ms) del próximo present() expira
        // siempre, para siempre -- exactamente la clase de bug que M10 ya había
        // cerrado, reabierta por esta rama. Si el device no se perdió, un submit
        // vacío (0 comandos) sobre la misma cola señaliza frameFence_ de forma
        // seguro y casi inmediata, dejando el estado recuperable en el próximo
        // frame; si se perdió, no se reintenta ningún submit (UB tras device
        // lost) y el caller detecta deviceLost() por otra vía (nativeIsDeviceLost).
        if (!ctx_->deviceLost()) {
            VkSubmitInfo emptySi{VK_STRUCTURE_TYPE_SUBMIT_INFO};
            vkQueueSubmit(ctx_->gfxQueue(), 1, &emptySi, frameFence_);
        }
        return false; // frame saltado -- no presentar un blit que nunca se ejecutó
    }

    VkPresentInfoKHR pi{VK_STRUCTURE_TYPE_PRESENT_INFO_KHR};
    pi.swapchainCount = 1;
    pi.pSwapchains = &swap_;
    pi.pImageIndices = &idx;
    VkResult pr = vkQueuePresentKHR(ctx_->gfxQueue(), &pi);
    if (pr == VK_SUBOPTIMAL_KHR) needsRecreate_ = true; // reconstruir al INICIO del proximo present()
    else if (pr != VK_SUCCESS) ctx_->checkResult(pr, "PreviewSurface::present/vkQueuePresentKHR");
    return pr == VK_SUCCESS || pr == VK_SUBOPTIMAL_KHR;
}

void PreviewSurface::destroySwapchain() {
    for (auto v : views_) vkDestroyImageView(ctx_->device(), v, nullptr);
    views_.clear();
    images_.clear();
    if (swap_) vkDestroySwapchainKHR(ctx_->device(), swap_, nullptr);
    swap_ = VK_NULL_HANDLE;
}

void PreviewSurface::destroy() {
    if (!ctx_) return;
    vkDeviceWaitIdle(ctx_->device());
    destroySwapchain();
    if (cmd_) { ctx_->freeCmd(cmd_); cmd_ = VK_NULL_HANDLE; } // GPU idle → seguro
    if (acquireSem_) vkDestroySemaphore(ctx_->device(), acquireSem_, nullptr);
    if (frameFence_) vkDestroyFence(ctx_->device(), frameFence_, nullptr);
    if (surface_) vkDestroySurfaceKHR(ctx_->instance(), surface_, nullptr);
#if defined(__ANDROID__)
    if (window_) ANativeWindow_release(window_);
    window_ = nullptr;
#endif
    acquireSem_ = VK_NULL_HANDLE; frameFence_ = VK_NULL_HANDLE;
    surface_ = VK_NULL_HANDLE; ctx_ = nullptr;
}

} // namespace dcore
