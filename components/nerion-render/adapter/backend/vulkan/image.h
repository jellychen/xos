/**
 * @file image.h
 * @brief Owns a Vulkan image and its bound device allocation.
 */

#ifndef NXR_RENDER_ADAPTER_VULKAN_IMAGE_H
#define NXR_RENDER_ADAPTER_VULKAN_IMAGE_H

#include "../../../core/pixel-size.h"
#include "context.h"

#include <cstdint>

namespace XOS::Nerion::Detail {

/**
 * @brief Device-local Vulkan image used by render and transfer passes.
 */
class VulkanImage final {
public:

    /**
     * @brief Allocate a 2D image or a 3D volume with the requested format and usage.
     * @param flags Optional native creation requirements, such as programmable depth samples.
     * @param volume Keep the 3D image type even for a single slice.
     */
    VulkanImage(
        const VulkanContext&  context,
        PixelSize             size,
        VkFormat              format,
        VkImageUsageFlags     usage,
        std::uint32_t         mipLevels = 1,
        std::uint32_t         depth     = 1,
        VkSampleCountFlagBits samples   = VK_SAMPLE_COUNT_1_BIT,
        VkImageCreateFlags    flags     = 0,
        bool                  volume    = false);

    /**
     * @brief Destroy the image before releasing the backing device allocation.
     */
    ~VulkanImage();

    /**
     * @brief Disallows duplicating ownership of the owned Vulkan resources.
     */
    VulkanImage(const VulkanImage&) = delete;

    /**
     * @brief Disallows replacing the owned Vulkan resources by copy.
     */
    VulkanImage& operator=(const VulkanImage&) = delete;

    /**
     * @brief Native image name for encoding operations.
     */
    VkImage image_{VK_NULL_HANDLE};

    /**
     * @brief View for attachment or shader access, including all allocated mip levels.
     */
    VkImageView view_{VK_NULL_HANDLE};

    /**
     * @brief Extent in pixels, retained for target-cache reuse.
     */
    PixelSize size_;

    /**
     * @brief Number of allocated levels, including the base image.
     */
    std::uint32_t mip_levels_;

    /**
     * @brief Depth in voxels. A regular 2D image has one slice.
     */
    std::uint32_t depth_;

private:

    /**
     * @brief Release any resources created before a failure.
     */
    void Reset() noexcept;

    /**
     * @brief Borrowed parent device, which outlives this image.
     */
    VkDevice device_;

    /**
     * @brief Device-local allocation bound at offset zero.
     */
    VkDeviceMemory memory_{VK_NULL_HANDLE};
};

}  // namespace XOS::Nerion::Detail
#endif
