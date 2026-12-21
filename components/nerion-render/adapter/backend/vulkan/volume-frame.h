/**
 * @file volume-frame.h
 * @brief Vulkan resources owned by a single fenced frame slot.
 */

#ifndef NXR_RENDER_VULKAN_VOLUME_FRAME_H
#define NXR_RENDER_VULKAN_VOLUME_FRAME_H

#include "volume-binding.h"

namespace XOS::Nerion::Detail {

/**
 * @brief Prepare one record per camera draw. Commit uploads only on successful submission.
 */
struct VulkanVolumeFrame {
    /**
     * @brief Binding order follows render pass traversal, including repeated camera views.
     */
    std::vector<std::unique_ptr<VulkanVolumeBinding>> bindings_;
    std::size_t                                       used_{};

    /**
     * @brief Images pending submission and staging allocations protected by this slot.
     */
    std::vector<std::shared_ptr<VulkanVolumeTexture>> pending_;
    std::vector<std::shared_ptr<VulkanBuffer>>        uploads_;

    /**
     * @brief Recycle the slot after its fence signals or a recording attempt was abandoned.
     */
    void Begin() {
        used_ = 0;
        pending_.clear();
        uploads_.clear();
    }

    /**
     * @brief Publish copies to later submissions on the same queue and retire unused bindings.
     */
    void Commit() noexcept {
        for (const auto& texture : pending_) {
            texture->staging_.reset();
        }
        pending_.clear();
        bindings_.resize(used_);
    }
};

}  // namespace XOS::Nerion::Detail
#endif
