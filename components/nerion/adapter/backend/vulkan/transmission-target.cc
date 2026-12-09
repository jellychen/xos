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
      owned_(
          std::in_place,
          context,
          size,
          format,
          VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT |
              VK_IMAGE_USAGE_SAMPLED_BIT,
          std::bit_width(static_cast<std::uint32_t>(std::max(size.width_, size.height_)))),
      image_(*owned_) {
    BindImage(layout);
}

/**
 * @brief Build a sampler binding for the captured scene image.
 * @param context Device that owns the descriptor and the capture.
 * @param source Borrowed resolved opaque color and its derived levels.
 * @param format Native format of the resolved image.
 * @param layout Scene input layout used by the forward glass pipeline.
 */
VulkanTransmissionTarget::VulkanTransmissionTarget(
    const VulkanContext&  context,
    const VulkanImage&    source,
    VkFormat              format,
    VkDescriptorSetLayout layout)
    : device_(context.device_), format_(format), image_(source) {
    BindImage(layout);
}

/**
 * @brief Allocate the descriptor pointing to the active radiance image and its mip range.
 * @param layout Per-view inputs expected by the forward pipeline.
 */
void VulkanTransmissionTarget::BindImage(VkDescriptorSetLayout layout) {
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
 * @brief Filter and publish the already-resolved image in place.
 * @param commands Command buffer receiving barriers and filtered blits.
 */
void VulkanTransmissionTarget::FilterResolved(VkCommandBuffer commands) const {
    FilterResolvedColor(commands, image_);
}

/**
 * @brief Drop the descriptor pool before destroying its sampled image.
 */
VulkanTransmissionTarget::~VulkanTransmissionTarget() {
    vkDestroyDescriptorPool(device_, pool_, nullptr);
}

/**
 * @brief Make the capture writable after the preceding view has sampled it.
 * @param commands Recording command buffer for the graphics and transfer queue.
 */
void VulkanTransmissionTarget::BeginCapture(VkCommandBuffer commands) const {
    constexpr auto transfer = VK_PIPELINE_STAGE_TRANSFER_BIT;
    // A later View may reuse the same capture in this command buffer. Wait for prior sampling
    // and transfer writes before discarding its contents.
    TransitionColorMips(
        commands,
        image_.image_,
        0,
        image_.mip_levels_,
        VK_IMAGE_LAYOUT_UNDEFINED,
        VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
        VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | transfer,
        transfer,
        VK_ACCESS_TRANSFER_WRITE_BIT,
        VK_ACCESS_TRANSFER_WRITE_BIT);
}

/**
 * @brief Replace a uniform backdrop with its single premultiplied color.
 * @param commands Recording command buffer that receives the clear and layout transition.
 * @param color Premultiplied clear already used by the opaque scene render pass.
 */
void VulkanTransmissionTarget::Fill(VkCommandBuffer commands, const VkClearColorValue& color)
    const {
    BeginCapture(commands);
    constexpr VkImageSubresourceRange range{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    vkCmdClearColorImage(
        commands, image_.image_, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &color, 1, &range);
    GenerateColorMipmaps(commands, image_, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT);
}

/**
 * @brief Record the clipped copy and mip chain. The source must be transfer-readable.
 * @param commands Recording command buffer that receives the GPU work.
 * @param source Resolved opaque color with the capture's format.
 * @param clip Pixel bounds restricting writes to the destination.
 * @param timingPool Optional elapsed-timestamp pool for GPU diagnosis.
 * @param copyEnd Query separating the backdrop copy from the mip chain.
 */
void VulkanTransmissionTarget::Capture(
    VkCommandBuffer    commands,
    const VulkanImage& source,
    PixelRect          clip,
    VkQueryPool        timingPool,
    std::uint32_t      copyEnd) const {
    constexpr auto destination = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    BeginCapture(commands);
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
        source.image_,
        VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
        image_.image_,
        destination,
        1,
        &copy);
    if (timingPool) {
        vkCmdWriteTimestamp(commands, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, timingPool, copyEnd);
    }
    std::uint32_t firstLevel = 0;
    // A full-size copy preserves the original mip-zero texels and filter footprint. Build
    // level one from that original source so the two writes need no barrier between them.
    if (image_.mip_levels_ > 1 && clip.x_ == 0 && clip.y_ == 0 && clip.Size() == source.size_) {
        const PixelSize next{
            std::max(1, source.size_.width_ / 2), std::max(1, source.size_.height_ / 2)};
        BlitColorMip(commands, source.image_, 0, source.size_, image_.image_, 1, next);
        firstLevel = 1;
    }
    GenerateColorMipmaps(commands, image_, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, firstLevel);
}

}  // namespace XOS::Nerion::Detail
