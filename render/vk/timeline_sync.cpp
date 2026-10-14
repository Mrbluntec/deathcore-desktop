#include "timeline_sync.h"

namespace dcore {

bool TimelineSync::init(VulkanContext& ctx) {
    ctx_ = &ctx;
    VkSemaphoreTypeCreateInfo st{VK_STRUCTURE_TYPE_SEMAPHORE_TYPE_CREATE_INFO};
    st.semaphoreType = VK_SEMAPHORE_TYPE_TIMELINE;
    st.initialValue = 0;
    VkSemaphoreCreateInfo ci{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO, &st};
    return vkCreateSemaphore(ctx.device(), &ci, nullptr, &sem_) == VK_SUCCESS;
}

uint64_t TimelineSync::completed() const {
    uint64_t v = 0;
    vkGetSemaphoreCounterValue(ctx_->device(), sem_, &v);
    return v;
}

bool TimelineSync::cpuWait(uint64_t value, uint64_t timeoutNs) {
    VkSemaphoreWaitInfo wi{VK_STRUCTURE_TYPE_SEMAPHORE_WAIT_INFO};
    wi.semaphoreCount = 1;
    wi.pSemaphores = &sem_;
    wi.pValues = &value;
    return vkWaitSemaphores(ctx_->device(), &wi, timeoutNs) == VK_SUCCESS;
}

void TimelineSync::destroy() {
    if (ctx_ && sem_ != VK_NULL_HANDLE)
        vkDestroySemaphore(ctx_->device(), sem_, nullptr);
    sem_ = VK_NULL_HANDLE;
    ctx_ = nullptr;
}

} // namespace dcore
