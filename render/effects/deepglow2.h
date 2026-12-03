#pragma once
// ESCRITORIO · Nodo Vulkan de Deep Glow 2 (pirámide multi-pasada).
#include "../vk/effect_node.h"
#include "../vk/gpu_image.h"
#include "../vk/descriptor_pool.h"
#include "../../core/effects/deepglow2.h"
#include <array>

namespace dcore {

class DeepGlow2Effect : public GpuEffectNode {
public:
    Property<float> radius{64.f};
    Property<float> exposure{1.25f};
    Property<float> threshold{0.45f};
    Property<float> thresholdSmooth{0.25f};
    Property<float> falloff{1.6f};
    Property<float> aspectRatio{0.f};
    Property<float> chromaticAb{0.f};
    Property<float> tintR{1.f};
    Property<float> tintG{1.f};
    Property<float> tintB{1.f};
    Property<float> unmult{0.f};

    explicit DeepGlow2Effect(VulkanContext& ctx);
    ~DeepGlow2Effect() override;

    void fillParams(TimeUs t, void* out) override;
    void apply(VkCommandBuffer cmd, GpuImage& in, GpuImage& out,
               DescriptorPool& pool, TimeUs t) override;

private:
    struct Push {
        float texelSize[2];
        float filterRadius[2];
        float threshold;
        float thresholdSmooth;
        float exposure;
        float levelWeight;
        float chromaticAb;
        float unmult;
        float tintR;
        float tintG;
        float tintB;
        int stage;
        int hasAux;
        int _pad0;
    };

    bool ensureMips(const DeepGlow2Plan& plan, VkFormat fmt);
    void destroyMips();
    bool runPass(VkCommandBuffer cmd, GpuImage& tex0, GpuImage& tex1,
                 GpuImage& dst, DescriptorPool& pool, const Push& push);

    std::array<GpuImage, DeepGlow2Plan::kMaxLevels> mipDown_{};
    std::array<GpuImage, DeepGlow2Plan::kMaxLevels> mipUp_{};
};

} // namespace dcore
