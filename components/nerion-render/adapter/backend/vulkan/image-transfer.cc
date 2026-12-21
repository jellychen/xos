/**
 * @file image-transfer.cc
 * @brief Share color image barriers and mipmap generation between uploads and render captures.
 */

#include "image-transfer.h"

#include <algorithm>
#include <array>

namespace XOS::Nerion::Detail {
namespace {

/**
 * @brief Describe one color subresource transition without recording it yet.
 * @param image Image addressed by this barrier.
 * @param base First covered level.
 * @param levels Number of consecutive covered levels.
 * @param before Current layout of those levels.
 * @param after Layout required by their next consumer.
 * @param sourceAccess Access bits to make available.
 * @param destinationAccess Access bits that must see the result.
 * @return Native barrier that can be recorded alone or alongside adjacent ranges.
 */
[[nodiscard]] VkImageMemoryBarrier ColorMipBarrier(
    VkImage       image,
    std::uint32_t base,
    std::uint32_t levels,
    VkImageLayout before,
    VkImageLayout after,
    VkAccessFlags sourceAccess,
    VkAccessFlags destinationAccess) noexcept {
    return {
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
}

}  // namespace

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
    const auto barrier =
        ColorMipBarrier(image, base, levels, before, after, sourceAccess, destinationAccess);
    vkCmdPipelineBarrier(
        commands, sourceStage, destinationStage, 0, 0, nullptr, 0, nullptr, 1, &barrier);
}

/**
 * @brief Filter a complete color level without changing any subresource layouts.
 * @param commands Recording command buffer for the transfer queue.
 * @param source Image available for transfer reads.
 * @param sourceLevel Level to filter.
 * @param sourceSize Entire source extent, in texels.
 * @param destination Image available for transfer writes.
 * @param destinationLevel Level receiving the filtered result.
 * @param destinationSize Entire result extent, in texels.
 */
void BlitColorMip(
    VkCommandBuffer commands,
    VkImage         source,
    std::uint32_t   sourceLevel,
    PixelSize       sourceSize,
    VkImage         destination,
    std::uint32_t   destinationLevel,
    PixelSize       destinationSize) {
    const VkImageBlit blit{
        .srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, sourceLevel, 0, 1},
        .srcOffsets     = {{}, {sourceSize.width_, sourceSize.height_, 1}},
        .dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, destinationLevel, 0, 1},
        .dstOffsets     = {{}, {destinationSize.width_, destinationSize.height_, 1}},
    };
    vkCmdBlitImage(
        commands,
        source,
        VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
        destination,
        VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
        1,
        &blit,
        VK_FILTER_LINEAR);
}

namespace {

/**
 * @brief Halve each initialized level in linear color before making the whole image sampleable.
 * @param commands Native command recording context for the current frame.
 * @param texture Texture used as input or storage by the operation.
 * @param sampled Stages that sample from the completed image.
 * @param firstLevel Highest level already populated and available in transfer-destination layout.
 * @param resolvedBase Whether the scene's freshly resolved base is already transfer-readable.
 * @pre A resolved base implies firstLevel is zero and the image has derived levels.
 */
void BuildColorMipChain(
    VkCommandBuffer      commands,
    const VulkanImage&   texture,
    VkPipelineStageFlags sampled,
    std::uint32_t        firstLevel,
    bool                 resolvedBase) {
    constexpr auto transfer    = VK_PIPELINE_STAGE_TRANSFER_BIT;
    constexpr auto write       = VK_ACCESS_TRANSFER_WRITE_BIT;
    constexpr auto read        = VK_ACCESS_TRANSFER_READ_BIT;
    constexpr auto destination = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    constexpr auto source      = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    constexpr auto ready       = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    PixelSize      size{
        std::max(1, texture.size_.width_ >> firstLevel),
        std::max(1, texture.size_.height_ >> firstLevel)};
    // Each completed mip becomes the source of the next one. Transition that level before the blit
    // reads it.
    const auto last = texture.mip_levels_ - 1;
    for (std::uint32_t level = firstLevel + 1; level <= last; ++level) {
        if (!resolvedBase || level != 1) {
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
        }
        const PixelSize next{std::max(1, size.width_ / 2), std::max(1, size.height_ / 2)};
        BlitColorMip(commands, texture.image_, level - 1, size, texture.image_, level, next);
        size = next;
    }
    constexpr auto shaderRead = VK_ACCESS_SHADER_READ_BIT;
    if (last == firstLevel) {
        // Every level was populated by the producer and is still in the same layout.
        TransitionColorMips(
            commands,
            texture.image_,
            0,
            texture.mip_levels_,
            destination,
            ready,
            transfer,
            sampled,
            write,
            shaderRead);
        return;
    }

    // The whole chain has one consumer. Publish the written tail, the levels read during
    // generation, and the optional untouched prefix together despite their different layouts.
    std::array<VkImageMemoryBarrier, 3> barriers;
    const VkAccessFlags                 previous =
        read | write | (resolvedBase ? VkAccessFlags{VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT} : 0u);
    barriers[0] = ColorMipBarrier(
        texture.image_, firstLevel, last - firstLevel, source, ready, previous, shaderRead);
    barriers[1] = ColorMipBarrier(texture.image_, last, 1, destination, ready, write, shaderRead);
    if (firstLevel) {
        barriers[2] =
            ColorMipBarrier(texture.image_, 0, firstLevel, destination, ready, write, shaderRead);
    }
    const VkPipelineStageFlags producers =
        transfer |
        (resolvedBase ? VkPipelineStageFlags{VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT} : 0u);
    vkCmdPipelineBarrier(
        commands,
        producers,
        sampled,
        0,
        0,
        nullptr,
        0,
        nullptr,
        firstLevel ? 3 : 2,
        barriers.data());
}

}  // namespace

/**
 * @brief Filter an uploaded or copied image whose initialized levels are transfer destinations.
 * @param commands Command buffer receiving the transfer chain.
 * @param texture Color image that supplies its own derived levels.
 * @param sampled Stages reading the completed image.
 * @param firstLevel Highest level already written into the transfer destination.
 */
void GenerateColorMipmaps(
    VkCommandBuffer      commands,
    const VulkanImage&   texture,
    VkPipelineStageFlags sampled,
    std::uint32_t        firstLevel) {
    BuildColorMipChain(commands, texture, sampled, firstLevel, false);
}

/**
 * @brief Filter a separate opaque resolve and publish all levels with its original base.
 * @param commands Command buffer ordering the resolve and subsequent glass draw.
 * @param texture Color attachment in raster layout with no consumer until this operation.
 */
void FilterResolvedColor(VkCommandBuffer commands, const VulkanImage& texture) {
    constexpr auto attachment = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    constexpr auto raster     = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    constexpr auto transfer   = VK_PIPELINE_STAGE_TRANSFER_BIT;
    constexpr auto fragment   = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
    constexpr auto colorWrite = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    constexpr auto read       = VK_ACCESS_SHADER_READ_BIT;
    if (texture.mip_levels_ == 1) {
        // A single texel already supplies the complete mip pyramid.
        TransitionColorMips(
            commands,
            texture.image_,
            0,
            1,
            attachment,
            VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
            raster,
            fragment,
            colorWrite,
            read);
        return;
    }

    // Begin both subresource transitions together. A later View can reuse the target, so
    // earlier fragment accesses and transfer writes must finish before replacing its mips.
    const std::array barriers{
        ColorMipBarrier(
            texture.image_,
            0,
            1,
            attachment,
            VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
            colorWrite,
            VK_ACCESS_TRANSFER_READ_BIT),
        ColorMipBarrier(
            texture.image_,
            1,
            texture.mip_levels_ - 1,
            VK_IMAGE_LAYOUT_UNDEFINED,
            VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
            read | VK_ACCESS_TRANSFER_WRITE_BIT,
            VK_ACCESS_TRANSFER_WRITE_BIT),
    };
    vkCmdPipelineBarrier(
        commands,
        raster | fragment | transfer,
        transfer,
        0,
        0,
        nullptr,
        0,
        nullptr,
        barriers.size(),
        barriers.data());
    BuildColorMipChain(commands, texture, fragment, 0, true);
}

}  // namespace XOS::Nerion::Detail
