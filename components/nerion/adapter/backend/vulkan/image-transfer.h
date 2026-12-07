/**
 * @file image-transfer.h
 * @brief Vulkan transfer operations for contiguous color mip ranges.
 */

#ifndef NXR_ADAPTER_VULKAN_IMAGE_TRANSFER_H
#define NXR_ADAPTER_VULKAN_IMAGE_TRANSFER_H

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
 * @brief Generate lower mips from copied level zero and expose the whole image to shader reads.
 * @param sampled Shader stages that may sample the completed image.
 * @note All levels must initially be in transfer-destination layout.
 */
void GenerateColorMipmaps(
    VkCommandBuffer      commands,
    const VulkanImage&   texture,
    VkPipelineStageFlags sampled);

}  // namespace XOS::Nerion::Detail

#endif
