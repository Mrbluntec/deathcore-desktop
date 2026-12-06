#pragma once
// Renderizador Vulkan 3D modular (Bloque B1):
//   - Recibe exclusivamente `dcore::Scene3DFrame` del núcleo (cero Qt, cero UI).
//   - Gestiona caché GPU de geometría y texturas por `PreparedMeshAsset::signature`.
//   - Ejecuta shadow map D32 + depth pre-pass (para recorte por intersección cuando
//     hay targetIndex >= 0) + pase PBR multi-luz con soporte opcional de profundidad
//     compartida (`sharedDepth`) para unificación 3D con Compositor (Bloque B3).
#include "vulkan_context.h"
#include "gpu_image.h"
#include "../../core/graphics/scene3d.h"
#include <cstddef>
#include <cstdint>
#include <unordered_map>
#include <vector>

namespace dcore {

struct Mesh3DRenderOptions {
    bool clearColor = true;
    bool clearDepth = true;
    bool isolateTarget = true;       // si targetIndex >= 0: depth pre-pass otros + color solo target
    bool shadowsOnSingleMesh = false;
    GpuImage* sharedDepth = nullptr; // si se pasa (D32_SFLOAT W×H), se usa en lugar del Z interno
    bool depthMapEnabled = false;    // remapear z_ndc = alpha + beta / clip.w (compatibilidad compositor)
    float depthAlpha = 0.f;
    float depthBeta = 0.f;
};

class Mesh3DRenderer {
public:
    Mesh3DRenderer() = default;
    ~Mesh3DRenderer() { shutdown(); }
    Mesh3DRenderer(const Mesh3DRenderer&) = delete;
    Mesh3DRenderer& operator=(const Mesh3DRenderer&) = delete;

    bool init(VulkanContext& ctx, VkFormat outFormat,
              const uint32_t* vsSpv, size_t vsSize,
              const uint32_t* fsSpv, size_t fsSize,
              const uint32_t* shadowVsSpv, size_t shadowVsSize,
              const uint32_t* shadowFsSpv, size_t shadowFsSize);
    void shutdown();

    bool isValid() const {
        return colorTriPipe_ != VK_NULL_HANDLE && shadowPipe_ != VK_NULL_HANDLE;
    }

    // Avanza contador de frame y libera buffers diferidos con >= kRetireFrames de edad.
    void beginFrame();

    // Dibuja la escena 3D en `target` (que queda en VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL
    // o SHADER_READ_ONLY según lo transicione el llamador; internamente termina en
    // COLOR_ATTACHMENT_OPTIMAL para encadenar con Compositor).
    bool drawScene(VkCommandBuffer cmd, const Scene3DFrame& scene, GpuImage& target,
                   const Mesh3DRenderOptions& opts = {});

    size_t cachedMeshCount() const { return cache_.size(); }

private:
    static constexpr uint32_t kShadowSize = 1024;
    static constexpr uint32_t kMaxCachedMeshes = 48;
    static constexpr uint32_t kRingUboSlots = 64;
    static constexpr uint32_t kDescriptorSetCount = 512;
    static constexpr uint64_t kRetireFrames = 4;

    struct GpuBuffer {
        VkBuffer buf = VK_NULL_HANDLE;
        VkDeviceMemory mem = VK_NULL_HANDLE;
        VkDeviceSize size = 0;
        void* mapped = nullptr;
    };

    struct CachedMesh {
        uint64_t signature = 0;
        uint64_t lastUsedFrame = 0;
        GpuBuffer vb;
        GpuBuffer triIb;
        GpuBuffer wireIb;
        uint32_t vertexCount = 0;
        uint32_t triIndexCount = 0;
        uint32_t wireIndexCount = 0;
        std::vector<GpuImage> textures;
    };

    struct RetiredResource {
        uint64_t frameStamp = 0;
        VkBuffer buf = VK_NULL_HANDLE;
        VkDeviceMemory mem = VK_NULL_HANDLE;
        GpuImage image;
    };

    bool createHostBuffer(VkDeviceSize size, VkBufferUsageFlags usage, const void* initialData,
                          bool keepMapped, GpuBuffer* out);
    void retireBuffer(GpuBuffer& b);
    void retireImage(GpuImage& img);
    void drainRetired(bool forceAll);

    const CachedMesh* ensureMeshCached(VkCommandBuffer cmd, const PreparedMeshAsset& asset);
    bool ensureDepthTarget(uint32_t w, uint32_t h);
    bool ensureShadowTarget();
    void evictOldestIfNeeded();

    VulkanContext* ctx_ = nullptr;
    VkFormat outFormat_ = VK_FORMAT_R8G8B8A8_UNORM;

    VkDescriptorSetLayout dsl_ = VK_NULL_HANDLE;
    VkPipelineLayout pipeLayout_ = VK_NULL_HANDLE;
    VkPipelineLayout shadowLayout_ = VK_NULL_HANDLE;
    VkPipeline colorTriPipe_ = VK_NULL_HANDLE;
    VkPipeline colorWirePipe_ = VK_NULL_HANDLE;
    VkPipeline shadowPipe_ = VK_NULL_HANDLE;

    VkSampler texSampler_ = VK_NULL_HANDLE;
    VkSampler shadowSampler_ = VK_NULL_HANDLE;
    GpuImage whiteTex_;

    VkDescriptorPool descPool_ = VK_NULL_HANDLE;
    std::vector<VkDescriptorSet> descSets_;
    uint32_t descCursor_ = 0;

    GpuBuffer uboRing_;
    VkDeviceSize uboStride_ = 256;
    uint32_t uboCursor_ = 0;

    GpuImage depthTex_;
    GpuImage shadowTex_;

    uint64_t frameStamp_ = 0;
    std::unordered_map<uint64_t, CachedMesh> cache_;
    std::vector<RetiredResource> retired_;
};

} // namespace dcore
