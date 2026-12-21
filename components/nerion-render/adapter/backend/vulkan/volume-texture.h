/**
 * @file volume-texture.h
 * @brief Immutable Vulkan scalar image or one-dimensional transfer chain.
 */

#ifndef NXR_RENDER_VULKAN_VOLUME_TEXTURE_H
#define NXR_RENDER_VULKAN_VOLUME_TEXTURE_H

#include "../../volume-draw.h"
#include "buffer.h"
#include "image.h"

namespace XOS::Nerion::Detail {

/**
 * @brief Share images across views. Keep upload memory until the submitting slot retires.
 */
struct VulkanVolumeTexture {
    /**
     * @brief Device-local sampled image and staging data for the first accepted submission.
     */
    std::unique_ptr<VulkanImage>  image_;
    std::shared_ptr<VulkanBuffer> staging_;

    /**
     * @brief Packed buffer regions for the grid or the transfer function mip levels.
     */
    std::vector<VkBufferImageCopy> copies_;

    /**
     * @brief Build the staging payload without submitting work or waiting for the queue.
     * @param context Owning device.
     * @param draw Immutable scalar samples and transfer levels.
     * @param ramp Select transfer colors instead of scalar density.
     */
    VulkanVolumeTexture(const VulkanContext& context, const VolumeDraw& draw, bool ramp);

    /**
     * @brief Record one upload before the first render pass consuming this image.
     * @param commands Primary command buffer outside a render pass.
     */
    void Encode(VkCommandBuffer commands) const;
};

}  // namespace XOS::Nerion::Detail
#endif
