#include "gpu_image.h"

namespace dcore {

GpuImage& GpuImage::operator=(GpuImage&& o) noexcept {
    if (this != &o) {
        destroy();
        image = o.image; view = o.view; mem = o.mem;
        width = o.width; height = o.height; format = o.format;
        layout = o.layout; ctx_ = o.ctx_;
        o.image = VK_NULL_HANDLE; o.view = VK_NULL_HANDLE; o.mem = VK_NULL_HANDLE;
        o.ctx_ = nullptr;
    }
    return *this;
}

GpuImage GpuImage::create(VulkanContext& ctx, uint32_t w, uint32_t h,
                          VkFormat fmt, VkImageUsageFlags usage) {
    GpuImage img;
    img.ctx_ = &ctx; img.width = w; img.height = h; img.format = fmt;

    VkImageCreateInfo ici{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    ici.imageType = VK_IMAGE_TYPE_2D;
    ici.format = fmt;
    ici.extent = {w, h, 1};
    ici.mipLevels = 1;
    ici.arrayLayers = 1;
    ici.samples = VK_SAMPLE_COUNT_1_BIT;
    ici.tiling = VK_IMAGE_TILING_OPTIMAL;
    ici.usage = usage;
    ici.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    if (vkCreateImage(ctx.device(), &ici, nullptr, &img.image) != VK_SUCCESS) return {};

    VkMemoryRequirements req;
    vkGetImageMemoryRequirements(ctx.device(), img.image, &req);
    VkMemoryAllocateInfo mai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    mai.allocationSize = req.size;
    mai.memoryTypeIndex = ctx.findMemoryType(req.memoryTypeBits,
                                             VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    if (mai.memoryTypeIndex == UINT32_MAX ||
        vkAllocateMemory(ctx.device(), &mai, nullptr, &img.mem) != VK_SUCCESS ||
        vkBindImageMemory(ctx.device(), img.image, img.mem, 0) != VK_SUCCESS) {
        img.destroy();
        return {};
    }

    VkImageViewCreateInfo vci{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    vci.image = img.image;
    vci.viewType = VK_IMAGE_VIEW_TYPE_2D;
    vci.format = fmt;
    vci.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    if (vkCreateImageView(ctx.device(), &vci, nullptr, &img.view) != VK_SUCCESS) {
        img.destroy();
        return {};
    }
    return img;
}

void GpuImage::transition(VkCommandBuffer cmd, VkImageLayout to) {
    if (layout == to) return;
    VkImageMemoryBarrier2 b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2};
    b.srcStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
    b.srcAccessMask = VK_ACCESS_2_MEMORY_WRITE_BIT;
    b.dstStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
    b.dstAccessMask = VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT;
    b.oldLayout = layout;
    b.newLayout = to;
    b.image = image;
    b.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    VkDependencyInfo dep{VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
    dep.imageMemoryBarrierCount = 1;
    dep.pImageMemoryBarriers = &b;
    vkCmdPipelineBarrier2(cmd, &dep);
    layout = to;
}

void GpuImage::destroy() {
    if (!ctx_) return;
    if (view != VK_NULL_HANDLE)  vkDestroyImageView(ctx_->device(), view, nullptr);
    if (image != VK_NULL_HANDLE) vkDestroyImage(ctx_->device(), image, nullptr);
    if (mem != VK_NULL_HANDLE)   vkFreeMemory(ctx_->device(), mem, nullptr);
    view = VK_NULL_HANDLE; image = VK_NULL_HANDLE; mem = VK_NULL_HANDLE;
    ctx_ = nullptr;
}

} // namespace dcore
