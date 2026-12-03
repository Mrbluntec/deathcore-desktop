#include "deepglow2.h"
#include <algorithm>

namespace dcore {

DeepGlow2Effect::DeepGlow2Effect(VulkanContext& ctx) {
    init(ctx, "shaders/fullscreen.vert.spv", "shaders/deepglow2.frag.spv",
         sizeof(Push), "deep_glow", /*extraCombinedSamplers=*/1);
    addParam("radius", &radius);
    addParam("exposure", &exposure);
    addParam("threshold", &threshold);
    addParam("thresholdSmooth", &thresholdSmooth);
    addParam("falloff", &falloff);
    addParam("aspectRatio", &aspectRatio);
    addParam("chromaticAb", &chromaticAb);
    addParam("tintR", &tintR);
    addParam("tintG", &tintG);
    addParam("tintB", &tintB);
    addParam("unmult", &unmult);
}

DeepGlow2Effect::~DeepGlow2Effect() {
    destroyMips();
}

void DeepGlow2Effect::destroyMips() {
    for (auto& img : mipDown_) img.destroy();
    for (auto& img : mipUp_) img.destroy();
}

bool DeepGlow2Effect::ensureMips(const DeepGlow2Plan& plan, VkFormat fmt) {
    const VkFormat f = fmt != VK_FORMAT_UNDEFINED ? fmt : VK_FORMAT_R8G8B8A8_UNORM;
    const VkImageUsageFlags usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
    for (int i = 0; i < plan.numLevels; ++i) {
        const uint32_t w = std::max(1u, plan.levels[i].width);
        const uint32_t h = std::max(1u, plan.levels[i].height);
        if (!mipDown_[i].image || mipDown_[i].width != w || mipDown_[i].height != h || mipDown_[i].format != f) {
            mipDown_[i].destroy();
            mipDown_[i] = GpuImage::create(*ctx_, w, h, f, usage);
            if (!mipDown_[i].image) return false;
        }
        if (!mipUp_[i].image || mipUp_[i].width != w || mipUp_[i].height != h || mipUp_[i].format != f) {
            mipUp_[i].destroy();
            mipUp_[i] = GpuImage::create(*ctx_, w, h, f, usage);
            if (!mipUp_[i].image) return false;
        }
    }
    return true;
}

void DeepGlow2Effect::fillParams(TimeUs t, void* out) {
    auto* p = static_cast<Push*>(out);
    *p = {};
    p->threshold = threshold.evaluate(t);
    p->thresholdSmooth = thresholdSmooth.evaluate(t);
    p->exposure = exposure.evaluate(t);
    p->chromaticAb = chromaticAb.evaluate(t);
    p->unmult = unmult.evaluate(t);
    p->tintR = tintR.evaluate(t);
    p->tintG = tintG.evaluate(t);
    p->tintB = tintB.evaluate(t);
}

bool DeepGlow2Effect::runPass(VkCommandBuffer cmd, GpuImage& tex0, GpuImage& tex1,
                              GpuImage& dst, DescriptorPool& pool, const Push& push) {
    VkDescriptorSet set = pool.alloc(prog_->dsl);
    if (set == VK_NULL_HANDLE) return false;

    tex0.transition(cmd, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    if (&tex1 != &tex0) tex1.transition(cmd, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    dst.transition(cmd, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);

    VkDescriptorImageInfo infos[2] = {
        {prog_->sampler, tex0.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
        {prog_->sampler, tex1.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
    };
    VkWriteDescriptorSet writes[2]{};
    for (int i = 0; i < 2; ++i) {
        writes[i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        writes[i].dstSet = set;
        writes[i].dstBinding = uint32_t(i);
        writes[i].descriptorCount = 1;
        writes[i].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        writes[i].pImageInfo = &infos[i];
    }
    vkUpdateDescriptorSets(ctx_->device(), 2, writes, 0, nullptr);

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

void DeepGlow2Effect::apply(VkCommandBuffer cmd, GpuImage& in, GpuImage& out,
                            DescriptorPool& pool, TimeUs t) {
    if (!isValid()) { fallbackCopy(cmd, in, out); return; }

    DeepGlow2Params dp{};
    dp.radius = std::max(0.f, radius.evaluate(t));
    dp.exposure = std::max(0.f, exposure.evaluate(t));
    dp.threshold = threshold.evaluate(t);
    dp.thresholdSmooth = thresholdSmooth.evaluate(t);
    dp.falloff = falloff.evaluate(t);
    dp.aspectRatio = aspectRatio.evaluate(t);
    dp.chromaticAb = std::max(0.f, chromaticAb.evaluate(t));
    dp.tintR = std::max(0.f, tintR.evaluate(t));
    dp.tintG = std::max(0.f, tintG.evaluate(t));
    dp.tintB = std::max(0.f, tintB.evaluate(t));
    dp.unmult = std::clamp(unmult.evaluate(t), 0.f, 1.f);

    if (dp.radius <= 0.01f || dp.exposure <= 0.001f) {
        if (dp.unmult < 0.999f) {
            fallbackCopy(cmd, in, out);
            return;
        }
    }

    const DeepGlow2Plan plan = planDeepGlow2(in.width, in.height, dp);
    if (plan.numLevels <= 0 || !ensureMips(plan, in.format)) {
        fallbackCopy(cmd, in, out);
        return;
    }

    Push basePush{};
    basePush.threshold = dp.threshold;
    basePush.thresholdSmooth = dp.thresholdSmooth;
    basePush.exposure = dp.exposure;
    basePush.chromaticAb = dp.chromaticAb;
    basePush.unmult = dp.unmult;
    basePush.tintR = dp.tintR;
    basePush.tintG = dp.tintG;
    basePush.tintB = dp.tintB;

    // 0. Prefilter: in -> mipDown_[0]
    Push p0 = basePush;
    p0.texelSize[0] = 1.f / float(std::max(1u, in.width));
    p0.texelSize[1] = 1.f / float(std::max(1u, in.height));
    p0.stage = 0;
    p0.hasAux = 0;
    if (!runPass(cmd, in, in, mipDown_[0], pool, p0)) { fallbackCopy(cmd, in, out); return; }

    // 1. Downsample chain: mipDown_[i-1] -> mipDown_[i]
    for (int i = 1; i < plan.numLevels; ++i) {
        Push pd = basePush;
        pd.texelSize[0] = 1.f / float(std::max(1u, mipDown_[i - 1].width));
        pd.texelSize[1] = 1.f / float(std::max(1u, mipDown_[i - 1].height));
        pd.stage = 1;
        pd.hasAux = 0;
        if (!runPass(cmd, mipDown_[i - 1], mipDown_[i - 1], mipDown_[i], pool, pd)) {
            fallbackCopy(cmd, in, out);
            return;
        }
    }

    // 2. Upsample + falloff accumulation: mipDown_[i] + mipUp_[i+1] -> mipUp_[i]
    for (int i = plan.numLevels - 1; i >= 0; --i) {
        const bool hasLower = (i + 1 < plan.numLevels);
        GpuImage& lower = hasLower ? mipUp_[i + 1] : mipDown_[i];
        Push pu = basePush;
        pu.texelSize[0] = 1.f / float(std::max(1u, lower.width));
        pu.texelSize[1] = 1.f / float(std::max(1u, lower.height));
        pu.filterRadius[0] = plan.levels[i].filterRadiusX;
        pu.filterRadius[1] = plan.levels[i].filterRadiusY;
        pu.levelWeight = plan.levels[i].weight;
        pu.stage = 2;
        pu.hasAux = hasLower ? 1 : 0;
        if (!runPass(cmd, mipDown_[i], lower, mipUp_[i], pool, pu)) {
            fallbackCopy(cmd, in, out);
            return;
        }
    }

    // 3. Composite: in + mipUp_[0] -> out
    Push pc = basePush;
    pc.texelSize[0] = 1.f / float(std::max(1u, out.width));
    pc.texelSize[1] = 1.f / float(std::max(1u, out.height));
    pc.stage = 3;
    pc.hasAux = 1;
    if (!runPass(cmd, in, mipUp_[0], out, pool, pc)) {
        fallbackCopy(cmd, in, out);
    }
}

} // namespace dcore
