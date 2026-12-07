/**
 * @file image-transfer.cc
 * @brief Share color image barriers and mipmap generation between uploads and render captures.
 */

#include "image-transfer.h"

#include <algorithm>

namespace XOS::Nerion::Detail {

/**
 * @brief Publish a layout and access transition for a contiguous range of color mip levels.
 * @param commands Native command recording context for the current frame.
 * @param image Image resource accessed by the operation.
 * @param base Base offset, resource or value for the operation.
 * @param levels Number or range of mip levels to process.
 * @param before Previously observed state or earlier value.
 * @param after Newly observed state or later value.
 * @param sourceStage Vulkan pipeline stage providing the prior access.
 * @param destinationStage Vulkan pipeline stage that consumes the resource next.
 * @param sourceAccess Vulkan access mask for the prior operation.
 * @param destinationAccess Vulkan access mask required by the next operation.
 */
void TransitionColorMips(
    VkCommandBuffer      commands,
    VkImage              image,
    std::uint32_t        base,
    std::uint32_t        levels,
    VkImageLayout        before,
    VkImageLayout        after,
    VkPipelineStageFlags sourceStage,
    VkPipelineStageFlags destinationStage,
    VkAccessFlags        sourceAccess,
    VkAccessFlags        destinationAccess) {
    const VkImageMemoryBarrier barrier{
        .sType               = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
        .srcAccessMask       = sourceAccess,
        .dstAccessMask       = destinationAccess,
        .oldLayout           = before,
        .newLayout           = after,
        .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .image               = image,
        .subresourceRange    = {VK_IMAGE_ASPECT_COLOR_BIT, base, levels, 0, 1},
    };
    vkCmdPipelineBarrier(
        commands, sourceStage, destinationStage, 0, 0, nullptr, 0, nullptr, 1, &barrier);
}

/**
 * @brief Halve each initialized level in linear color before making the whole image sampleable.
 * @param commands Native command recording context for the current frame.
 * @param texture Texture used as input or storage by the operation.
 * @param sampled Whether the resource is read through a shader sampler.
 */
void GenerateColorMipmaps(
    VkCommandBuffer      commands,
    const VulkanImage&   texture,
    VkPipelineStageFlags sampled) {
    constexpr auto transfer    = VK_PIPELINE_STAGE_TRANSFER_BIT;
    constexpr auto write       = VK_ACCESS_TRANSFER_WRITE_BIT;
    constexpr auto read        = VK_ACCESS_TRANSFER_READ_BIT;
    constexpr auto destination = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    constexpr auto source      = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    constexpr auto ready       = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    auto           size        = texture.size_;
    // Each completed mip becomes the source of the next one. Transition that level before the blit
    // reads it.
    for (std::uint32_t level = 1; level < texture.mip_levels_; ++level) {
        TransitionColorMips(
            commands,
            texture.image_,
            level - 1,
            1,
            destination,
            source,
            transfer,
            transfer,
            write,
            read);
        const PixelSize   next{std::max(1, size.width_ / 2), std::max(1, size.height_ / 2)};
        const VkImageBlit blit{
            .srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, level - 1, 0, 1},
            .srcOffsets     = {{}, {size.width_, size.height_, 1}},
            .dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, level, 0, 1},
            .dstOffsets     = {{}, {next.width_, next.height_, 1}},
        };
        vkCmdBlitImage(
            commands,
            texture.image_,
            source,
            texture.image_,
            destination,
            1,
            &blit,
            VK_FILTER_LINEAR);
        size = next;
    }
    const auto last = texture.mip_levels_ - 1;
    if (last != 0) {
        TransitionColorMips(
            commands,
            texture.image_,
            0,
            last,
            source,
            ready,
            transfer,
            sampled,
            read | write,
            VK_ACCESS_SHADER_READ_BIT);
    }
    TransitionColorMips(
        commands,
        texture.image_,
        last,
        1,
        destination,
        ready,
        transfer,
        sampled,
        write,
        VK_ACCESS_SHADER_READ_BIT);
}

}  // namespace XOS::Nerion::Detail
