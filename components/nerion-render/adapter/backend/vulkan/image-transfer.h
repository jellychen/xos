/**
 * @file image-transfer.h
 * @brief Vulkan transfer operations for contiguous color mip ranges.
 */

#ifndef NXR_RENDER_ADAPTER_VULKAN_IMAGE_TRANSFER_H
#define NXR_RENDER_ADAPTER_VULKAN_IMAGE_TRANSFER_H

#include "image.h"

namespace XOS::Nerion::Detail {

/**
 * @brief Publish a layout and access transition for a contiguous range of color mip levels.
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
    VkAccessFlags        destinationAccess);

/**
 * @brief Downsample one full native color level with the hardware's linear filter.
 * @param commands Recording command buffer for the transfer queue.
 * @param source Image whose selected level is in transfer-source layout.
 * @param sourceLevel Level within the source image.
 * @param sourceSize Physical extent of the entire source level.
 * @param destination Image whose selected level is in transfer-destination layout.
 * @param destinationLevel Level within the destination image.
 * @param destinationSize Physical extent of the entire destination level.
 */
void BlitColorMip(
    VkCommandBuffer commands,
    VkImage         source,
    std::uint32_t   sourceLevel,
    PixelSize       sourceSize,
    VkImage         destination,
    std::uint32_t   destinationLevel,
    PixelSize       destinationSize);

/**
 * @brief Generate lower mips from an initialized prefix and expose the image to shader reads.
 * @param commands Recording command buffer that receives the blits and transitions.
 * @param texture Color allocation with every mip in transfer-destination layout.
 * @param sampled Shader stages that may sample the completed image.
 * @param firstLevel Highest already initialized level, zero for ordinary level-zero uploads.
 * @note All levels must initially be in transfer-destination layout.
 */
void GenerateColorMipmaps(
    VkCommandBuffer      commands,
    const VulkanImage&   texture,
    VkPipelineStageFlags sampled,
    std::uint32_t        firstLevel = 0);

/**
 * @brief Filter a scene resolve directly and publish its complete mip chain for glass.
 * @param commands Command buffer ordering the opaque resolve before transfer and sampling.
 * @param texture Image with mip zero in color-attachment layout after the opaque draw.
 * @details The lower levels are replaced after all previous glass samples finish.
 */
void FilterResolvedColor(VkCommandBuffer commands, const VulkanImage& texture);

}  // namespace XOS::Nerion::Detail

#endif
