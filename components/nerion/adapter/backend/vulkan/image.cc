/**
 * @file image.cc
 * @brief Allocates transfer and render images in device-local Vulkan memory.
 */

#include "image.h"

namespace XOS::Nerion::Detail {

/**
 * @brief Allocate an image with the requested format, usage, and number of slices.
 * @param context Borrowed graphics context that must outlive the allocated resource.
 * @param extent Image dimensions in pixels.
 * @param format Native format for the allocated image.
 * @param usage Native usage flags describing the permitted operations.
 * @param mipLevels Number of mip levels, including the base image.
 * @param depth Number of voxels on the third axis, one for 2D images.
 * @param samples Native raster sample count for 2D attachments.
 * @param flags Optional native image creation requirements.
 * @param volume Require a three-dimensional view for a one-slice grid.
 */
VulkanImage::VulkanImage(
    const VulkanContext&  context,
    PixelSize             extent,
    VkFormat              format,
    VkImageUsageFlags     usage,
    std::uint32_t         mipLevels,
    std::uint32_t         depth,
    VkSampleCountFlagBits samples,
    VkImageCreateFlags    flags,
    bool                  volume)
    : size_(extent), mip_levels_(mipLevels), depth_(depth), device_(context.device_) {
    const VkImageCreateInfo info{
        .sType     = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
        .flags     = flags,
        .imageType = !volume && depth_ == 1 ? VK_IMAGE_TYPE_2D : VK_IMAGE_TYPE_3D,
        .format    = format,
        .extent =
            {static_cast<uint32_t>(size_.width_), static_cast<uint32_t>(size_.height_), depth_},
        .mipLevels     = mip_levels_,
        .arrayLayers   = 1,
        .samples       = samples,
        .tiling        = VK_IMAGE_TILING_OPTIMAL,
        .usage         = usage,
        .sharingMode   = VK_SHARING_MODE_EXCLUSIVE,
        .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED,
    };
    try {
        CheckVulkan(vkCreateImage(device_, &info, nullptr, &image_), "Creating Vulkan image");
        VkMemoryRequirements requirements{};
        vkGetImageMemoryRequirements(device_, image_, &requirements);
        const VkMemoryAllocateInfo allocation{
            .sType           = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
            .allocationSize  = requirements.size,
            .memoryTypeIndex = context.MemoryType(
                requirements.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT),
        };
        CheckVulkan(
            vkAllocateMemory(device_, &allocation, nullptr, &memory_),
            "Allocating Vulkan image memory");
        CheckVulkan(vkBindImageMemory(device_, image_, memory_, 0), "Binding Vulkan image memory");
        if (usage & (VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT |
                     VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT)) {
            const VkImageAspectFlags    aspect = usage & VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT
                                                     ? VK_IMAGE_ASPECT_DEPTH_BIT
                                                     : VK_IMAGE_ASPECT_COLOR_BIT;
            const VkImageViewCreateInfo attachment{
                .sType            = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
                .image            = image_,
                .viewType         = !volume && depth_ == 1 ? VK_IMAGE_VIEW_TYPE_2D : VK_IMAGE_VIEW_TYPE_3D,
                .format           = format,
                .subresourceRange = {aspect, 0, mip_levels_, 0, 1},
            };
            CheckVulkan(
                vkCreateImageView(device_, &attachment, nullptr, &view_),
                "Creating Vulkan image view");
        }
    } catch (...) {
        Reset();
        throw;
    }
}

/**
 * @brief Destroy the image before releasing the backing device allocation.
 */
VulkanImage::~VulkanImage() {
    Reset();
}

/**
 * @brief Release any resources created before a failure.
 */
void VulkanImage::Reset() noexcept {
    vkDestroyImageView(device_, view_, nullptr);
    vkDestroyImage(device_, image_, nullptr);
    vkFreeMemory(device_, memory_, nullptr);
}

}  // namespace XOS::Nerion::Detail
