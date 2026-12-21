/**
 * @file volume-binding.h
 * @brief Fence-protected descriptors and camera state for one Vulkan volume dispatch.
 */

#ifndef NXR_RENDER_VULKAN_VOLUME_BINDING_H
#define NXR_RENDER_VULKAN_VOLUME_BINDING_H

#include "volume-texture.h"

namespace XOS::Nerion::Detail {

/**
 * @brief Reuse one binding per volume occurrence in a frame slot.
 */
struct VulkanVolumeBinding {
    /**
     * @brief Device owning the private descriptor pool and its single set.
     */
    VkDevice         device_{};
    VkDescriptorPool pool_{};
    VkDescriptorSet  set_{};

    /**
     * @brief Camera constants can change only after the slot fence. Placements are immutable.
     */
    std::unique_ptr<VulkanBuffer> camera_;
    std::shared_ptr<VulkanBuffer> placements_;

    /**
     * @brief Retain only GPU data while in flight. Never retain the source scene.
     */
    std::shared_ptr<VulkanVolumeTexture> field_, ramp_;
    std::weak_ptr<const VolumeDraw>      owner_;

    /**
     * @brief Destroy the descriptor pool before releasing its referenced buffers.
     */
    ~VulkanVolumeBinding() {
        if (pool_) {
            vkDestroyDescriptorPool(device_, pool_, nullptr);
        }
    }
};

}  // namespace XOS::Nerion::Detail
#endif
