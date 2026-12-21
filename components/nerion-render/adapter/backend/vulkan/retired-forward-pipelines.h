/**
 * @file retired-forward-pipelines.h
 * @brief Owns evicted Vulkan pipeline handles through completion of their last readers.
 */

#ifndef NXR_RENDER_ADAPTER_VULKAN_RETIRED_FORWARD_PIPELINES_H
#define NXR_RENDER_ADAPTER_VULKAN_RETIRED_FORWARD_PIPELINES_H

#include <vulkan/vulkan.h>

#include <vector>

namespace XOS::Nerion::Detail {

/**
 * @brief Shared eviction batch retained by every unfinished frame that can reference its handles.
 * @details Reserve storage, move handles from the reusable cache, then attach the batch to the
 * pending slots. The logical device must outlive all of the frames.
 */
class VulkanRetiredForwardPipelines {
public:

    /**
     * @brief Create an empty retirement batch.
     * @param device Borrowed device that allocated the pipelines.
     */
    explicit VulkanRetiredForwardPipelines(VkDevice device) noexcept : device_(device) {
    }

    /**
     * @brief Destroy the batch after its final submission has completed.
     */
    ~VulkanRetiredForwardPipelines() {
        for (const auto pipeline : handles_) {
            vkDestroyPipeline(device_, pipeline, nullptr);
        }
    }

    /**
     * @brief Prevent two batches from owning the same native handles.
     */
    VulkanRetiredForwardPipelines(const VulkanRetiredForwardPipelines&) = delete;

    /**
     * @brief Prevent assignment from transferring already published native ownership.
     */
    VulkanRetiredForwardPipelines& operator=(const VulkanRetiredForwardPipelines&) = delete;

    /**
     * @brief Native handles removed from the forward pipeline cache.
     */
    std::vector<VkPipeline> handles_;

private:

    /**
     * @brief Device borrowed from the backend for batch destruction.
     */
    VkDevice device_;
};

}  // namespace XOS::Nerion::Detail
#endif
