#include "dof_bokeh.h"

namespace dcore {

DofBokehEffect::DofBokehEffect(VulkanContext& ctx) {
    init(ctx, "shaders/fullscreen.vert.spv", "shaders/dof_bokeh.frag.spv", sizeof(Params), "dof_bokeh");
}

void DofBokehEffect::apply(VkCommandBuffer cmd, GpuImage& in, GpuImage& out,
                           DescriptorPool& pool, TimeUs t) {
    if (!isValid()) { fallbackCopy(cmd, in, out); return; }
    VkDescriptorSet set = pool.alloc(prog_->dsl);
    if (set == VK_NULL_HANDLE) { fallbackCopy(cmd, in, out); return; }
    VkDescriptorImageInfo info{prog_->sampler, in.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    VkWriteDescriptorSet w{};
    w.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    w.dstSet = set;
    w.dstBinding = 0;
    w.descriptorCount = 1;
    w.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    w.pImageInfo = &info;
    vkUpdateDescriptorSets(ctx_->device(), 1, &w, 0, nullptr);

    uint8_t pushBlock[kMaxPush] = {};
    fillParams(t, pushBlock);
    in.transition(cmd, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    out.transition(cmd, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);

    VkRenderingAttachmentInfo att{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
    att.imageView = out.view;
    att.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    att.loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    att.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    VkRenderingInfo ri{VK_STRUCTURE_TYPE_RENDERING_INFO};
    ri.renderArea = {{0, 0}, {out.width, out.height}};
    ri.layerCount = 1; ri.colorAttachmentCount = 1; ri.pColorAttachments = &att;

    vkCmdBeginRendering(cmd, &ri);
    VkViewport vp{0, 0, float(out.width), float(out.height), 0.f, 1.f};
    vkCmdSetViewport(cmd, 0, 1, &vp);
    VkRect2D sc{{0, 0}, {out.width, out.height}};
    vkCmdSetScissor(cmd, 0, 1, &sc);
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, prog_->pipeline);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, prog_->layout,
                            0, 1, &set, 0, nullptr);
    if (prog_->pushSize > 0)
        vkCmdPushConstants(cmd, prog_->layout, VK_SHADER_STAGE_FRAGMENT_BIT, 0,
                           uint32_t(prog_->pushSize), pushBlock);
    vkCmdDraw(cmd, 3, 1, 0, 0);
    vkCmdEndRendering(cmd);
}

} // namespace dcore
