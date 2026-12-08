/**
 * @file transmission-target.cc
 * @brief Copy completed opaque color into the view's mipmapped glass backdrop.
 */

#include "transmission-target.h"
#include "image-transfer.h"

#include <algorithm>
#include <array>
#include <bit>

namespace XOS::Nerion::Detail {

/**
 * @brief Allocate a mipmapped capture and bind it through the scene's immutable sampler.
 * @param context Borrowed graphics context that must outlive the allocated resource.
 * @param size Physical dimensions in pixels.
 * @param format Native format for the allocated image.
 * @param layout Compatible layout that defines how the resources are bound.
 */
VulkanTransmissionTarget::VulkanTransmissionTarget(
    const VulkanContext&  context,
    PixelSize             size,
    VkFormat              format,
    VkDescriptorSetLayout layout)
    : device_(context.device_),
      format_(format),
      image_(
          context,
          size,
          format,
          VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT |
              VK_IMAGE_USAGE_SAMPLED_BIT,
          std::bit_width(static_cast<std::uint32_t>(std::max(size.width_, size.height_)))) {
    constexpr std::array poolSizes{
        VkDescriptorPoolSize{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 2},
        VkDescriptorPoolSize{        VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1}
    };
    const VkDescriptorPoolCreateInfo poolInfo{
        .sType         = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
        .maxSets       = 1,
        .poolSizeCount = static_cast<std::uint32_t>(poolSizes.size()),
        .pPoolSizes    = poolSizes.data()};
    CheckVulkan(
        vkCreateDescriptorPool(device_, &poolInfo, nullptr, &pool_),
        "Creating Vulkan transmission descriptor pool");
    try {
        const VkDescriptorSetAllocateInfo info{
            .sType              = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
            .descriptorPool     = pool_,
            .descriptorSetCount = 1,
            .pSetLayouts        = &layout};
        CheckVulkan(
            vkAllocateDescriptorSets(device_, &info, &descriptor_),
            "Allocating Vulkan transmission descriptor");
        const VkDescriptorImageInfo imageInfo{
            VK_NULL_HANDLE, image_.view_, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        const VkWriteDescriptorSet write{
            .sType           = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
            .dstSet          = descriptor_,
            .descriptorCount = 1,
            .descriptorType  = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
            .pImageInfo      = &imageInfo};
        vkUpdateDescriptorSets(device_, 1, &write, 0, nullptr);
    } catch (...) {
        vkDestroyDescriptorPool(device_, pool_, nullptr);
        throw;
    }
}

/**
 * @brief Drop the descriptor pool before destroying its sampled image.
 */
VulkanTransmissionTarget::~VulkanTransmissionTarget() {
    vkDestroyDescriptorPool(device_, pool_, nullptr);
}

/**
 * @brief Record the clipped copy and mip chain. The source must be transfer-readable.
 * @param commands Recording command buffer that receives the GPU work.
 * @param source Source image for the current pass.
 * @param clip Pixel bounds restricting writes to the destination.
 * @param timingPool Optional elapsed-timestamp pool for GPU diagnosis.
 * @param copyEnd Query separating the backdrop copy from the mip chain.
 */
void VulkanTransmissionTarget::Capture(
    VkCommandBuffer commands,
    VkImage         source,
    PixelRect       clip,
    VkQueryPool     timingPool,
    std::uint32_t   copyEnd) const {
    constexpr auto transfer    = VK_PIPELINE_STAGE_TRANSFER_BIT;
    constexpr auto fragment    = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
    constexpr auto write       = VK_ACCESS_TRANSFER_WRITE_BIT;
    constexpr auto destination = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    // Equal-sized Views can reuse this image within the same command buffer. Wait for the
    // prior glass samples and mip writes before discarding and replacing those pixels.
    TransitionColorMips(
        commands,
        image_.image_,
        0,
        image_.mip_levels_,
        VK_IMAGE_LAYOUT_UNDEFINED,
        destination,
        fragment | transfer,
        transfer,
        write,
        write);
    constexpr VkImageSubresourceLayers level{VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    const VkImageCopy                  copy{
                         .srcSubresource = level,
                         .srcOffset      = {clip.x_,                                  clip.y_, 0                                            },
                         .dstSubresource = level,
                         .extent         = {
                                            static_cast<std::uint32_t>(clip.width_), static_cast<std::uint32_t>(clip.height_), 1}
    };
    vkCmdCopyImage(
        commands,
        source,
        VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
        image_.image_,
        destination,
        1,
        &copy);
    if (timingPool) {
        vkCmdWriteTimestamp(commands, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, timingPool, copyEnd);
    }
    GenerateColorMipmaps(commands, image_, fragment);
}

}  // namespace XOS::Nerion::Detail
