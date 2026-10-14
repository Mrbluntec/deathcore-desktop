#pragma once
#include "vulkan_context.h"

namespace dcore {

// Timeline semaphore (core 1.3): orden GPU cross-stage sin fences CPU-side.
class TimelineSync {
public:
    bool init(VulkanContext& ctx);
    void destroy();

    uint64_t next() { return ++counter_; }        // valor a señalar para el frame actual
    uint64_t current() const { return counter_; }
    uint64_t completed() const;                   // confirmado por GPU

    bool cpuWait(uint64_t value, uint64_t timeoutNs = UINT64_MAX);

    VkSemaphore sem() const { return sem_; }

private:
    VulkanContext* ctx_ = nullptr;
    VkSemaphore sem_ = VK_NULL_HANDLE;
    uint64_t counter_ = 0;
};

} // namespace dcore
