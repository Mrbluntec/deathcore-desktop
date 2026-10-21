#include "gpu_transfer.h"
#include <cstring>

namespace dcore::desktop {

namespace {
struct HostBuffer {
    VkDevice dev = VK_NULL_HANDLE;
    VkBuffer buf = VK_NULL_HANDLE;
    VkDeviceMemory mem = VK_NULL_HANDLE;
    ~HostBuffer() {
        if (buf) vkDestroyBuffer(dev, buf, nullptr);
        if (mem) vkFreeMemory(dev, mem, nullptr);
    }
    bool create(VulkanContext& ctx, VkDeviceSize size, VkBufferUsageFlags usage) {
        dev = ctx.device();
        VkBufferCreateInfo bci{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
        bci.size = size;
        bci.usage = usage;
        bci.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
        if (vkCreateBuffer(dev, &bci, nullptr, &buf) != VK_SUCCESS) return false;
        VkMemoryRequirements req;
        vkGetBufferMemoryRequirements(dev, buf, &req);
        VkMemoryAllocateInfo mai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
        mai.allocationSize = req.size;
        mai.memoryTypeIndex = ctx.findMemoryType(req.memoryTypeBits,
            VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
        if (mai.memoryTypeIndex == UINT32_MAX) return false;
        if (vkAllocateMemory(dev, &mai, nullptr, &mem) != VK_SUCCESS) return false;
        return vkBindBufferMemory(dev, buf, mem, 0) == VK_SUCCESS;
    }
};

VkBufferImageCopy fullCopy(uint32_t w, uint32_t h) {
    VkBufferImageCopy r{};
    r.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    r.imageExtent = {w, h, 1};
    return r;
}
} // namespace

// La subida, con el formato que pida el llamador.
static GpuImage uploadRgbaN(VulkanContext& ctx, const uint8_t* rgba, uint32_t w, uint32_t h,
                            uint32_t bytesPerPixel, VkFormat format);

GpuImage uploadRgba(VulkanContext& ctx, const uint8_t* rgba, uint32_t w, uint32_t h) {
    return uploadRgbaN(ctx, rgba, w, h, 4, VK_FORMAT_R8G8B8A8_UNORM);
}

GpuImage uploadRgba16(VulkanContext& ctx, const uint8_t* rgba16, uint32_t w, uint32_t h) {
    return uploadRgbaN(ctx, rgba16, w, h, 8, VK_FORMAT_R16G16B16A16_UNORM);
}

GpuImage uploadRgbaN(VulkanContext& ctx, const uint8_t* rgba, uint32_t w, uint32_t h, uint32_t bytesPerPixel,
                     VkFormat format) {
    if (!rgba || w == 0 || h == 0) return {};
    const VkDeviceSize size = VkDeviceSize(w) * h * bytesPerPixel;
    HostBuffer staging;
    if (!staging.create(ctx, size, VK_BUFFER_USAGE_TRANSFER_SRC_BIT)) return {};
    void* mapped = nullptr;
    if (vkMapMemory(ctx.device(), staging.mem, 0, size, 0, &mapped) != VK_SUCCESS) return {};
    std::memcpy(mapped, rgba, size_t(size));
    vkUnmapMemory(ctx.device(), staging.mem);

    GpuImage img = GpuImage::create(ctx, w, h, format,
        VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT);
    if (!img.image) return {};

    VkCommandBuffer cmd = ctx.beginOneShot();
    img.transition(cmd, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    const VkBufferImageCopy region = fullCopy(w, h);
    vkCmdCopyBufferToImage(cmd, staging.buf, img.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
    img.transition(cmd, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    ctx.endOneShot(cmd); // envía y espera
    return img;
}

bool readbackRgba(VulkanContext& ctx, GpuImage& img, std::vector<uint8_t>& out) {
    if (!img.image || img.format != VK_FORMAT_R8G8B8A8_UNORM) return false;
    const VkDeviceSize size = VkDeviceSize(img.width) * img.height * 4;
    HostBuffer dst;
    if (!dst.create(ctx, size, VK_BUFFER_USAGE_TRANSFER_DST_BIT)) return false;

    const VkImageLayout previous = img.layout;
    VkCommandBuffer cmd = ctx.beginOneShot();
    img.transition(cmd, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
    const VkBufferImageCopy region = fullCopy(img.width, img.height);
    vkCmdCopyImageToBuffer(cmd, img.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, dst.buf, 1, &region);
    if (previous != VK_IMAGE_LAYOUT_UNDEFINED) img.transition(cmd, previous);
    ctx.endOneShot(cmd);

    void* mapped = nullptr;
    if (vkMapMemory(ctx.device(), dst.mem, 0, size, 0, &mapped) != VK_SUCCESS) return false;
    out.resize(size_t(size));
    std::memcpy(out.data(), mapped, size_t(size));
    vkUnmapMemory(ctx.device(), dst.mem);
    return true;
}

// ── FrameReadback ───────────────────────────────────────────────────────────
bool FrameReadback::create(VulkanContext& ctx, uint32_t w, uint32_t h, bool wide) {
    destroy();
    ctx_ = &ctx; w_ = w; h_ = h; wide_ = wide;
    const VkDeviceSize size = VkDeviceSize(w) * h * (wide ? 8 : 4);
    VkBufferCreateInfo bci{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    bci.size = size;
    bci.usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT;
    bci.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    if (vkCreateBuffer(ctx.device(), &bci, nullptr, &buf_) != VK_SUCCESS) { destroy(); return false; }
    VkMemoryRequirements req;
    vkGetBufferMemoryRequirements(ctx.device(), buf_, &req);
    VkMemoryAllocateInfo mai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    mai.allocationSize = req.size;
    // Con caché en la CPU si existe: la lectura de 8-33 MB por fotograma es mucho más rápida.
    mai.memoryTypeIndex = ctx.findMemoryType(req.memoryTypeBits,
        VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT | VK_MEMORY_PROPERTY_HOST_CACHED_BIT);
    if (mai.memoryTypeIndex == UINT32_MAX)
        mai.memoryTypeIndex = ctx.findMemoryType(req.memoryTypeBits,
            VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    if (mai.memoryTypeIndex == UINT32_MAX ||
        vkAllocateMemory(ctx.device(), &mai, nullptr, &mem_) != VK_SUCCESS ||
        vkBindBufferMemory(ctx.device(), buf_, mem_, 0) != VK_SUCCESS ||
        vkMapMemory(ctx.device(), mem_, 0, size, 0, &mapped_) != VK_SUCCESS) { destroy(); return false; }
    return true;
}

void FrameReadback::destroy() {
    if (!ctx_) return;
    if (mapped_) vkUnmapMemory(ctx_->device(), mem_);
    if (buf_) vkDestroyBuffer(ctx_->device(), buf_, nullptr);
    if (mem_) vkFreeMemory(ctx_->device(), mem_, nullptr);
    mapped_ = nullptr; buf_ = VK_NULL_HANDLE; mem_ = VK_NULL_HANDLE; ctx_ = nullptr;
}

// IEEE 754 binary16 -> float.
static float halfToFloat(uint16_t h) {
    const uint32_t sign = uint32_t(h >> 15) << 31;
    const uint32_t exp = (h >> 10) & 0x1F;
    const uint32_t man = h & 0x3FF;
    uint32_t bits;
    if (exp == 0) {
        if (man == 0) { bits = sign; }
        else {   // subnormal: se normaliza
            uint32_t e = 0, m = man;
            while (!(m & 0x400)) { m <<= 1; ++e; }
            m &= 0x3FF;
            bits = sign | ((127 - 15 - e) << 23) | (m << 13);
        }
    } else if (exp == 0x1F) {
        bits = sign | 0x7F800000u | (man << 13);   // infinito o NaN
    } else {
        bits = sign | ((exp + 127 - 15) << 23) | (man << 13);
    }
    float f;
    std::memcpy(&f, &bits, sizeof f);
    return f;
}

bool FrameReadback::read(GpuImage& img, uint8_t* dst) {
    if (!ctx_ || !mapped_ || !img.image || img.width != w_ || img.height != h_ || img.format != VK_FORMAT_R8G8B8A8_UNORM)
        return false;
    const VkImageLayout previous = img.layout;
    VkCommandBuffer cmd = ctx_->beginOneShot();
    img.transition(cmd, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
    const VkBufferImageCopy region = fullCopy(w_, h_);
    vkCmdCopyImageToBuffer(cmd, img.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, buf_, 1, &region);
    if (previous != VK_IMAGE_LAYOUT_UNDEFINED) img.transition(cmd, previous);
    ctx_->endOneShot(cmd);
    std::memcpy(dst, mapped_, size_t(w_) * h_ * 4);
    return true;
}

// La lectura en float: la imagen es RGBA16F (4 medios flotantes por píxel).
// El búfer de la GPU guarda medios flotantes de 16 bits; aquí se pasan a float
// (el apuntador del host es el que se copia).
bool FrameReadback::readFloat(GpuImage& img, float* dst) {
    if (!ctx_ || !mapped_ || !img.image || img.width != w_ || img.height != h_ ||
        img.format != VK_FORMAT_R16G16B16A16_SFLOAT)
        return false;
    const VkImageLayout previous = img.layout;
    VkCommandBuffer cmd = ctx_->beginOneShot();
    img.transition(cmd, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
    const VkBufferImageCopy region = fullCopy(w_, h_);
    vkCmdCopyImageToBuffer(cmd, img.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, buf_, 1, &region);
    if (previous != VK_IMAGE_LAYOUT_UNDEFINED) img.transition(cmd, previous);
    ctx_->endOneShot(cmd);
    // Los medios flotantes del búfer -> float.
    const uint16_t* half = static_cast<const uint16_t*>(mapped_);
    const size_t n = size_t(w_) * h_ * 4;
    for (size_t i = 0; i < n; ++i) dst[i] = halfToFloat(half[i]);
    return true;
}

// La lectura en 16 bits por canal (R16G16B16A16_UNORM): es el camino normal
// (la copia de una imagen flotante a la CPU se cuelga en MoltenVK).
bool FrameReadback::read16(GpuImage& img, uint16_t* dst) {
    if (!ctx_ || !mapped_ || !img.image || img.width != w_ || img.height != h_ ||
        img.format != VK_FORMAT_R16G16B16A16_UNORM)
        return false;
    const VkImageLayout previous = img.layout;
    VkCommandBuffer cmd = ctx_->beginOneShot();
    img.transition(cmd, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
    const VkBufferImageCopy region = fullCopy(w_, h_);
    vkCmdCopyImageToBuffer(cmd, img.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, buf_, 1, &region);
    if (previous != VK_IMAGE_LAYOUT_UNDEFINED) img.transition(cmd, previous);
    ctx_->endOneShot(cmd);
    std::memcpy(dst, mapped_, size_t(w_) * h_ * 8);
    return true;
}

// ── YuvTexture ──────────────────────────────────────────────────────────────
static constexpr VkFormat kNv12 = VK_FORMAT_G8_B8R8_2PLANE_420_UNORM;

bool YuvTexture::supported(VulkanContext& ctx) {
    if (!ctx.ycbcrSupported()) return false;
    VkFormatProperties fp{};
    vkGetPhysicalDeviceFormatProperties(ctx.gpu(), kNv12, &fp);
    const VkFormatFeatureFlags need = VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT |
        VK_FORMAT_FEATURE_TRANSFER_DST_BIT |
        VK_FORMAT_FEATURE_SAMPLED_IMAGE_YCBCR_CONVERSION_LINEAR_FILTER_BIT;
    const VkFormatFeatureFlags siting = VK_FORMAT_FEATURE_MIDPOINT_CHROMA_SAMPLES_BIT |
        VK_FORMAT_FEATURE_COSITED_CHROMA_SAMPLES_BIT;
    return (fp.optimalTilingFeatures & need) == need && (fp.optimalTilingFeatures & siting) != 0;
}

bool YuvTexture::create(VulkanContext& ctx, uint32_t w, uint32_t h, int colorMatrix, bool fullRange) {
    destroy();
    if (w == 0 || h == 0 || (w & 1) || (h & 1)) return false;
    ctx_ = &ctx; w_ = w; h_ = h; matrix_ = colorMatrix; fullRange_ = fullRange;

    VkFormatProperties fp{};
    vkGetPhysicalDeviceFormatProperties(ctx.gpu(), kNv12, &fp);
    const bool cosited = (fp.optimalTilingFeatures & VK_FORMAT_FEATURE_COSITED_CHROMA_SAMPLES_BIT) != 0;
    const bool midpoint = (fp.optimalTilingFeatures & VK_FORMAT_FEATURE_MIDPOINT_CHROMA_SAMPLES_BIT) != 0;

    VkSamplerYcbcrConversionCreateInfo cci{VK_STRUCTURE_TYPE_SAMPLER_YCBCR_CONVERSION_CREATE_INFO};
    cci.format = kNv12;
    cci.ycbcrModel = colorMatrix == 601 ? VK_SAMPLER_YCBCR_MODEL_CONVERSION_YCBCR_601
                   : colorMatrix == 2020 ? VK_SAMPLER_YCBCR_MODEL_CONVERSION_YCBCR_2020
                   : VK_SAMPLER_YCBCR_MODEL_CONVERSION_YCBCR_709;
    cci.ycbcrRange = fullRange ? VK_SAMPLER_YCBCR_RANGE_ITU_FULL : VK_SAMPLER_YCBCR_RANGE_ITU_NARROW;
    cci.components = {VK_COMPONENT_SWIZZLE_IDENTITY, VK_COMPONENT_SWIZZLE_IDENTITY,
                      VK_COMPONENT_SWIZZLE_IDENTITY, VK_COMPONENT_SWIZZLE_IDENTITY};
    // Posición de las muestras de color en H.264/HEVC: alineadas con la luz en
    // horizontal y a media altura en vertical. Se respeta si la GPU lo admite.
    cci.xChromaOffset = cosited ? VK_CHROMA_LOCATION_COSITED_EVEN : VK_CHROMA_LOCATION_MIDPOINT;
    cci.yChromaOffset = midpoint ? VK_CHROMA_LOCATION_MIDPOINT : VK_CHROMA_LOCATION_COSITED_EVEN;
    cci.chromaFilter = VK_FILTER_LINEAR;
    if (vkCreateSamplerYcbcrConversion(ctx.device(), &cci, nullptr, &conversion_) != VK_SUCCESS) { destroy(); return false; }
    VkSamplerYcbcrConversionInfo convInfo{VK_STRUCTURE_TYPE_SAMPLER_YCBCR_CONVERSION_INFO};
    convInfo.conversion = conversion_;

    VkImageCreateInfo ici{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    ici.imageType = VK_IMAGE_TYPE_2D;
    ici.format = kNv12;
    ici.extent = {w, h, 1};
    ici.mipLevels = 1;
    ici.arrayLayers = 1;
    ici.samples = VK_SAMPLE_COUNT_1_BIT;
    ici.tiling = VK_IMAGE_TILING_OPTIMAL;
    ici.usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    ici.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    if (vkCreateImage(ctx.device(), &ici, nullptr, &image_) != VK_SUCCESS) { destroy(); return false; }
    VkMemoryRequirements req;
    vkGetImageMemoryRequirements(ctx.device(), image_, &req);
    VkMemoryAllocateInfo mai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    mai.allocationSize = req.size;
    mai.memoryTypeIndex = ctx.findMemoryType(req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    if (mai.memoryTypeIndex == UINT32_MAX ||
        vkAllocateMemory(ctx.device(), &mai, nullptr, &mem_) != VK_SUCCESS ||
        vkBindImageMemory(ctx.device(), image_, mem_, 0) != VK_SUCCESS) { destroy(); return false; }

    VkImageViewCreateInfo vci{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    vci.pNext = &convInfo;
    vci.image = image_;
    vci.viewType = VK_IMAGE_VIEW_TYPE_2D;
    vci.format = kNv12;
    vci.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    if (vkCreateImageView(ctx.device(), &vci, nullptr, &view_) != VK_SUCCESS) { destroy(); return false; }

    VkSamplerCreateInfo sci{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
    sci.pNext = &convInfo;
    sci.magFilter = sci.minFilter = VK_FILTER_LINEAR; // debe coincidir con chromaFilter
    sci.addressModeU = sci.addressModeV = sci.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    if (vkCreateSampler(ctx.device(), &sci, nullptr, &sampler_) != VK_SUCCESS) { destroy(); return false; }

    const VkDeviceSize size = VkDeviceSize(w) * h + VkDeviceSize(w) * (h / 2); // Y + UV
    VkBufferCreateInfo bci{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    bci.size = size;
    bci.usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
    bci.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    if (vkCreateBuffer(ctx.device(), &bci, nullptr, &staging_) != VK_SUCCESS) { destroy(); return false; }
    vkGetBufferMemoryRequirements(ctx.device(), staging_, &req);
    mai.allocationSize = req.size;
    mai.memoryTypeIndex = ctx.findMemoryType(req.memoryTypeBits,
        VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    if (mai.memoryTypeIndex == UINT32_MAX ||
        vkAllocateMemory(ctx.device(), &mai, nullptr, &stagingMem_) != VK_SUCCESS ||
        vkBindBufferMemory(ctx.device(), staging_, stagingMem_, 0) != VK_SUCCESS ||
        vkMapMemory(ctx.device(), stagingMem_, 0, size, 0, &mapped_) != VK_SUCCESS) { destroy(); return false; }
    return true;
}

bool YuvTexture::upload(const uint8_t* y, int yStride, const uint8_t* uv, int uvStride) {
    if (!ctx_ || !mapped_ || !y || !uv) return false;
    auto* dst = static_cast<uint8_t*>(mapped_);
    for (uint32_t r = 0; r < h_; ++r) std::memcpy(dst + size_t(r) * w_, y + size_t(r) * yStride, w_);
    uint8_t* dstUv = dst + size_t(w_) * h_;
    for (uint32_t r = 0; r < h_ / 2; ++r) std::memcpy(dstUv + size_t(r) * w_, uv + size_t(r) * uvStride, w_);

    VkCommandBuffer cmd = ctx_->beginOneShot();
    VkImageMemoryBarrier2 b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2};
    b.srcStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
    b.dstStageMask = VK_PIPELINE_STAGE_2_COPY_BIT;
    b.dstAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
    b.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED; // el fotograma anterior no se conserva
    b.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.image = image_;
    b.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    VkDependencyInfo dep{VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
    dep.imageMemoryBarrierCount = 1;
    dep.pImageMemoryBarriers = &b;
    vkCmdPipelineBarrier2(cmd, &dep);

    VkBufferImageCopy regions[2]{};
    regions[0].imageSubresource = {VK_IMAGE_ASPECT_PLANE_0_BIT, 0, 0, 1};
    regions[0].imageExtent = {w_, h_, 1};
    regions[1].bufferOffset = VkDeviceSize(w_) * h_;
    regions[1].imageSubresource = {VK_IMAGE_ASPECT_PLANE_1_BIT, 0, 0, 1};
    regions[1].imageExtent = {w_ / 2, h_ / 2, 1};
    vkCmdCopyBufferToImage(cmd, staging_, image_, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 2, regions);

    b.srcStageMask = VK_PIPELINE_STAGE_2_COPY_BIT;
    b.srcAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
    b.dstStageMask = VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT;
    b.dstAccessMask = VK_ACCESS_2_SHADER_SAMPLED_READ_BIT;
    b.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    b.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    vkCmdPipelineBarrier2(cmd, &dep);
    ctx_->endOneShot(cmd);
    hasContent_ = true;
    return true;
}

void YuvTexture::destroy() {
    if (!ctx_) return;
    VkDevice dev = ctx_->device();
    if (sampler_) vkDestroySampler(dev, sampler_, nullptr);
    if (view_) vkDestroyImageView(dev, view_, nullptr);
    if (image_) vkDestroyImage(dev, image_, nullptr);
    if (mem_) vkFreeMemory(dev, mem_, nullptr);
    if (conversion_) vkDestroySamplerYcbcrConversion(dev, conversion_, nullptr);
    if (mapped_) vkUnmapMemory(dev, stagingMem_);
    if (staging_) vkDestroyBuffer(dev, staging_, nullptr);
    if (stagingMem_) vkFreeMemory(dev, stagingMem_, nullptr);
    sampler_ = VK_NULL_HANDLE; view_ = VK_NULL_HANDLE; image_ = VK_NULL_HANDLE; mem_ = VK_NULL_HANDLE;
    conversion_ = VK_NULL_HANDLE; mapped_ = nullptr; staging_ = VK_NULL_HANDLE; stagingMem_ = VK_NULL_HANDLE;
    hasContent_ = false;
    ctx_ = nullptr;
}

bool StreamTexture::create(VulkanContext& ctx, uint32_t w, uint32_t h, bool wide) {
    destroy();
    ctx_ = &ctx;
    wide_ = wide;
    const VkDeviceSize size = VkDeviceSize(w) * h * (wide ? 8 : 4);
    VkBufferCreateInfo bci{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    bci.size = size;
    bci.usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
    bci.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    if (vkCreateBuffer(ctx.device(), &bci, nullptr, &staging_) != VK_SUCCESS) { destroy(); return false; }
    VkMemoryRequirements req;
    vkGetBufferMemoryRequirements(ctx.device(), staging_, &req);
    VkMemoryAllocateInfo mai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    mai.allocationSize = req.size;
    mai.memoryTypeIndex = ctx.findMemoryType(req.memoryTypeBits,
        VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    if (mai.memoryTypeIndex == UINT32_MAX ||
        vkAllocateMemory(ctx.device(), &mai, nullptr, &stagingMem_) != VK_SUCCESS ||
        vkBindBufferMemory(ctx.device(), staging_, stagingMem_, 0) != VK_SUCCESS ||
        vkMapMemory(ctx.device(), stagingMem_, 0, size, 0, &mapped_) != VK_SUCCESS) { destroy(); return false; }
    image = GpuImage::create(ctx, w, h, wide ? VK_FORMAT_R16G16B16A16_UNORM : VK_FORMAT_R8G8B8A8_UNORM,
                             VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT);
    if (!image.image) { destroy(); return false; }
    return true;
}

bool StreamTexture::upload(const uint8_t* rgba) {
    if (!ctx_ || !mapped_ || !image.image || !rgba) return false;
    std::memcpy(mapped_, rgba, size_t(image.width) * image.height * (wide_ ? 8 : 4));
    VkCommandBuffer cmd = ctx_->beginOneShot();
    // El contenido anterior no interesa: partir de UNDEFINED evita conservarlo.
    image.layout = VK_IMAGE_LAYOUT_UNDEFINED;
    image.transition(cmd, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    const VkBufferImageCopy region = fullCopy(image.width, image.height);
    vkCmdCopyBufferToImage(cmd, staging_, image.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
    image.transition(cmd, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    ctx_->endOneShot(cmd);
    hasContent_ = true;
    return true;
}

void StreamTexture::destroy() {
    if (!ctx_) return;
    image.destroy();
    if (mapped_) { vkUnmapMemory(ctx_->device(), stagingMem_); mapped_ = nullptr; }
    if (staging_) { vkDestroyBuffer(ctx_->device(), staging_, nullptr); staging_ = VK_NULL_HANDLE; }
    if (stagingMem_) { vkFreeMemory(ctx_->device(), stagingMem_, nullptr); stagingMem_ = VK_NULL_HANDLE; }
    hasContent_ = false;
    ctx_ = nullptr;
}

} // namespace dcore::desktop
