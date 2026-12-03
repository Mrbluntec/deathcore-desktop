// RENDER · Sable de luz: el nodo de Vulkan (implementación).
//
// TRES PASADAS por fotograma, como Deep Glow 2: el efecto tiene sus propias
// texturas intermedias (la dilatación horizontal y la hoja) y las va rellenando
// antes del compuesto.
#include "saber.h"

#include <algorithm>
#include <cmath>

namespace dcore {

SaberEffect::SaberEffect(VulkanContext& ctx) {
    init(ctx, "shaders/fullscreen.vert.spv", "shaders/saber.frag.spv",
         sizeof(Push), "saber", /*extraCombinedSamplers=*/2);
    addParam("glowSize", &glowSize);
    addParam("glowSpread", &glowSpread);
    addParam("mix", &mix);
    addParam("mixGlow", &mixGlow);
    addParam("direction", &direction);
    addParam("softness", &softness);
    addParam("center", &center);
    addParam("feather", &feather);
    addParam("intensity", &intensity);
    addParam("heatAmount", &heatAmount);
    addParam("heatDirection", &heatDirection);
    addParam("heatCenter", &heatCenter);
    addParam("heatSpread", &heatSpread);
}

SaberEffect::~SaberEffect() = default;

void SaberEffect::fillParams(TimeUs t, void* out) {
    auto* p = static_cast<Push*>(out);
    *p = {};
    // Los valores que son los mismos en las TRES pasadas. Los que dependen
    // de la pasada (el radio de cada ventana, el texel y el stage) los
    // calcula apply(), que es quien sabe de qué pasada va.
    p->mixAmount = std::clamp(mix.evaluate(t), 0.f, 1.f);
    p->mixGlow = std::clamp(mixGlow.evaluate(t), 0.f, 1.f);
    p->intensity = std::clamp(intensity.evaluate(t), 0.f, 2.f);
    p->softness = std::clamp(softness.evaluate(t), 0.f, 1.f);
    p->direction = std::clamp(direction.evaluate(t), -1.f, 1.f);
    p->heatAmount = std::clamp(heatAmount.evaluate(t), 0.f, 1.f);
    p->heatDirection = std::clamp(heatDirection.evaluate(t), -1.f, 1.f);
    p->heatCenter = std::clamp(heatCenter.evaluate(t), 0.f, 1.f);
    p->heatSpread = std::clamp(heatSpread.evaluate(t), 0.f, 1.f);
}

bool SaberEffect::ensureScratch(uint32_t w, uint32_t h, VkFormat fmt) {
    const uint32_t width = std::max(1u, w);
    const uint32_t height = std::max(1u, h);
    const VkImageUsageFlags usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
    auto check = [&](GpuImage& img) {
        if (img.image && img.width == width && img.height == height && img.format == fmt) return true;
        img.destroy();
        img = GpuImage::create(*ctx_, width, height, fmt, usage);
        return img.image != VK_NULL_HANDLE;
    };
    return check(scratchH_) && check(scratchBeam_);
}

bool SaberEffect::runPass(VkCommandBuffer cmd, GpuImage& t0, GpuImage& t1, GpuImage& t2,
                           GpuImage& dst, DescriptorPool& pool, const Push& push) {
    VkDescriptorSet set = pool.alloc(prog_->dsl);
    if (set == VK_NULL_HANDLE) return false;

    t0.transition(cmd, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    if (&t1 != &t0) t1.transition(cmd, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    if (&t2 != &t0 && &t2 != &t1) t2.transition(cmd, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    dst.transition(cmd, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);

    VkDescriptorImageInfo infos[3] = {
        {prog_->sampler, t0.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
        {prog_->sampler, t1.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
        {prog_->sampler, t2.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
    };
    VkWriteDescriptorSet writes[3]{};
    for (int i = 0; i < 3; ++i) {
        writes[i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        writes[i].dstSet = set;
        writes[i].dstBinding = uint32_t(i);
        writes[i].descriptorCount = 1;
        writes[i].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        writes[i].pImageInfo = &infos[i];
    }
    vkUpdateDescriptorSets(ctx_->device(), 3, writes, 0, nullptr);

    VkRenderingAttachmentInfo att{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
    att.imageView = dst.view;
    att.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    att.loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    att.storeOp = VK_ATTACHMENT_STORE_OP_STORE;

    VkRenderingInfo ri{VK_STRUCTURE_TYPE_RENDERING_INFO};
    ri.renderArea = {{0, 0}, {dst.width, dst.height}};
    ri.layerCount = 1;
    ri.colorAttachmentCount = 1;
    ri.pColorAttachments = &att;

    vkCmdBeginRendering(cmd, &ri);
    VkViewport vp{0.f, 0.f, float(dst.width), float(dst.height), 0.f, 1.f};
    vkCmdSetViewport(cmd, 0, 1, &vp);
    VkRect2D sc{{0, 0}, {dst.width, dst.height}};
    vkCmdSetScissor(cmd, 0, 1, &sc);
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, prog_->pipeline);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, prog_->layout,
                            0, 1, &set, 0, nullptr);
    vkCmdPushConstants(cmd, prog_->layout, VK_SHADER_STAGE_FRAGMENT_BIT,
                       0, sizeof(Push), &push);
    vkCmdDraw(cmd, 3, 1, 0, 0);
    vkCmdEndRendering(cmd);
    return true;
}

void SaberEffect::apply(VkCommandBuffer cmd, GpuImage& in, GpuImage& out,
                         DescriptorPool& pool, TimeUs t) {
    if (!isValid()) { fallbackCopy(cmd, in, out); return; }

    // Los cuatro parámetros que deciden la GEOMETRÍA de la hoja. Los demás
    // (la mezcla, la intensidad, el calor) los lleva fillParams().
    LightSaberParams lp{};
    lp.glowSize = std::clamp(glowSize.evaluate(t), 0.f, 1.f);
    lp.glowSpread = std::clamp(glowSpread.evaluate(t), 0.f, 1.f);
    lp.center = std::clamp(center.evaluate(t), 0.f, 1.f);
    lp.feather = std::clamp(feather.evaluate(t), 0.f, 1.f);

    const float bladeRadius = saberBladeRadius(lp);
    const float glowRadius = saberGlowRadius(lp);
    // El núcleo: "center" dice qué fracción de la hoja es el núcleo blanco.
    // Su ventana (la mitad) es la dilatación horizontal de la primera pasada.
    const float coreRadius = bladeRadius * lp.center;
    const float horizRadius = std::floor(coreRadius * 0.5f);
    const float vertRadius = std::floor(bladeRadius - horizRadius);

    if (!ensureScratch(out.width, out.height, ctx_->workspaceFormat)) {
        fallbackCopy(cmd, in, out);
        return;
    }

    Push base{};
    fillParams(t, &base);   // los valores comunes a las tres pasadas
    base.texel[0] = 1.f / float(std::max(1u, out.width));
    base.texel[1] = 1.f / float(std::max(1u, out.height));
    base.horizRadius = horizRadius;
    base.vertRadius = vertRadius;
    base.glowRadius = glowRadius;

    // 0. La dilatación horizontal de la tinta.
    Push p0 = base;
    p0.stage = 0;
    if (!runPass(cmd, in, in, in, scratchH_, pool, p0)) {
        fallbackCopy(cmd, in, out);
        return;
    }
    // 1. La dilatación vertical: la hoja.
    Push p1 = base;
    p1.stage = 1;
    if (!runPass(cmd, scratchH_, scratchH_, scratchH_, scratchBeam_, pool, p1)) {
        fallbackCopy(cmd, in, out);
        return;
    }
    // 2. El compuesto.
    Push p2 = base;
    p2.stage = 2;
    if (!runPass(cmd, in, scratchH_, scratchBeam_, out, pool, p2)) {
        fallbackCopy(cmd, in, out);
    }
}

} // namespace dcore
