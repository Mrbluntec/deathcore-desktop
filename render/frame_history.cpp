#include "frame_history.h"
#include <algorithm>

namespace dcore {

bool GpuFrameHistory::init(VulkanContext& ctx, uint32_t w, uint32_t h, VkFormat fmt,
                        VkImageUsageFlags usage, int count) {
    destroy();
    count = std::max(1, count);
    images_.reserve(size_t(count));
    index_.assign(size_t(count), -1);
    for (int i = 0; i < count; ++i) {
        GpuImage img = GpuImage::create(ctx, w, h, fmt, usage);
        if (!img.image) { destroy(); return false; }
        images_.push_back(std::move(img));
    }
    next_ = 0;
    return true;
}

void GpuFrameHistory::destroy() {
    images_.clear();
    index_.clear();
    next_ = 0;
}

void GpuFrameHistory::reset() {
    std::fill(index_.begin(), index_.end(), int64_t(-1));
    next_ = 0;
}

int GpuFrameHistory::find(int64_t index) const {
    for (size_t i = 0; i < index_.size(); ++i)
        if (index_[i] == index) return int(i);
    return -1;
}

int GpuFrameHistory::reserve() {
    if (images_.empty()) return -1;
    const int slot = next_;
    next_ = (next_ + 1) % int(images_.size());
    index_[size_t(slot)] = -1;   // se está rellenando: todavía no es válido
    return slot;
}

void GpuFrameHistory::commit(int slot, int64_t index) {
    if (slot < 0 || slot >= int(index_.size())) return;
    index_[size_t(slot)] = index;
}

int GpuFrameHistory::store(VkCommandBuffer cmd, const GpuImage& src, int64_t index) {
    if (images_.empty() || !src.image) return -1;
    // Si el fotograma ya está (el mismo índice), se reutiliza su slot: no
    // hace falta volver a copiarlo.
    const int existing = find(index);
    const int slot = (existing >= 0) ? existing : next_;
    if (existing < 0) next_ = (next_ + 1) % int(images_.size());

    GpuImage& dst = images_[size_t(slot)];
    if (dst.width != src.width || dst.height != src.height || dst.format != src.format)
        return -1;   // tamaños distintos: no se puede copiar (no debería pasar)

    const_cast<GpuImage&>(src).transition(cmd, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
    dst.transition(cmd, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    VkImageCopy copy{};
    copy.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    copy.dstSubresource = copy.srcSubresource;
    copy.extent = {src.width, src.height, 1};
    vkCmdCopyImage(cmd, src.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                   dst.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &copy);
    // El destino queda listo para el sampleo.
    dst.transition(cmd, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    index_[size_t(slot)] = index;
    return slot;
}

} // namespace dcore
