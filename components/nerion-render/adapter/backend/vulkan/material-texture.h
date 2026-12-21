/**
 * @file material-texture.h
 * @brief Device-local image and sampler shared by draws using an immutable texture.
 */

#ifndef NXR_RENDER_ADAPTER_VULKAN_MATERIAL_TEXTURE_H
#define NXR_RENDER_ADAPTER_VULKAN_MATERIAL_TEXTURE_H

#include "image.h"

namespace XOS::Nerion::Detail {

/**
 * @brief Keep an image alive in the cache and in every frame that samples it.
 */
struct VulkanMaterialTexture {
    /**
     * @brief Allocate an image whose levels are filled in queue order before it is sampled.
     */
    VulkanMaterialTexture(
        const VulkanContext& context,
        PixelSize            size,
        VkFormat             format,
        VkImageUsageFlags    usage,
        std::uint32_t        levels,
        VkSampler            sampler,
        std::uint32_t        depth = 1)
        : image_(context, size, format, usage, levels, depth), sampler_(sampler) {
    }

    /**
     * @brief Device-local texels and their sampled image view.
     */
    VulkanImage image_;

    /**
     * @brief Cached material sampler, or null for a pass with immutable sampler bindings.
     */
    VkSampler sampler_;

    /**
     * @brief True once upload commands have been submitted to the graphics queue.
     */
    bool uploaded_{};
};

}  // namespace XOS::Nerion::Detail
#endif
