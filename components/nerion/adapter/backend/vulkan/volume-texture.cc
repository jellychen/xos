/**
 * @file volume-texture.cc
 * @brief Upload scalar grids and explicit color levels through the graphics queue.
 */

#include "volume-texture.h"
#include "image-transfer.h"

#include <cstring>

namespace XOS::Nerion::Detail {

/**
 * @brief Pack a single staging buffer in mip order. Preserve non-byte scalar values.
 * @param context Device owning the allocations.
 * @param draw Immutable source data.
 * @param ramp Select the transfer function instead of the grid.
 */
VulkanVolumeTexture::VulkanVolumeTexture(
    const VulkanContext& context,
    const VolumeDraw&    draw,
    bool                 ramp) {
    const auto      bytes  = ramp ? std::vector<std::uint8_t>{} : draw.PackSamples();
    const auto      format = ramp            ? VK_FORMAT_R32G32B32A32_SFLOAT
                             : bytes.empty() ? VK_FORMAT_R32_SFLOAT
                                             : VK_FORMAT_R8_UNORM;
    const auto      levels = std::max(1u, ramp ? unsigned(draw.colors_.size()) : 1u);
    const PixelSize extent =
        ramp ? PixelSize{draw.colors_.empty() ? 1 : int(draw.colors_[0].size()), 1}
             : PixelSize{draw.size_.x, draw.size_.y};
    const auto depth = ramp ? 1u : unsigned(draw.size_.z);
    image_           = std::make_unique<VulkanImage>(
        context,
        extent,
        format,
        VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
        levels,
        depth,
        VK_SAMPLE_COUNT_1_BIT,
        0,
        !ramp);

    /*
     * Scalar uploads contain one level. Every transfer entry is a float4,
     * which also maintains Vulkan's required buffer offset alignment.
     */
    std::size_t total = 0;
    for (unsigned i = 0; i < levels; ++i) {
        const unsigned width = unsigned(extent.width_) >> i;
        copies_.push_back({
            .bufferOffset     = total,
            .imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, i, 0, 1},
            .imageExtent      = {width, unsigned(extent.height_), depth}
        });
        total += ramp            ? width * sizeof(glm::vec4)
                 : bytes.empty() ? draw.samples_->size() * sizeof(float)
                                 : bytes.size();
    }
    staging_   = std::make_shared<VulkanBuffer>(context, total, VK_BUFFER_USAGE_TRANSFER_SRC_BIT);
    auto* data = staging_->Bytes().data();
    if (!ramp) {
        const void* source =
            bytes.empty() ? static_cast<const void*>(draw.samples_->data()) : bytes.data();
        std::memcpy(data, source, total);
    } else if (draw.colors_.empty()) {
        std::memset(data, 0, total);
    } else {
        for (unsigned i = 0; i < levels; ++i) {
            const auto& level = draw.colors_[i];
            std::memcpy(
                data + copies_[i].bufferOffset, level.data(), level.size() * sizeof(glm::vec4));
        }
    }
}

/**
 * @brief Order all mip writes before any later fragment reads on this queue.
 * @param commands Recording buffer outside a render pass.
 */
void VulkanVolumeTexture::Encode(VkCommandBuffer commands) const {
    TransitionColorMips(
        commands,
        image_->image_,
        0,
        image_->mip_levels_,
        VK_IMAGE_LAYOUT_UNDEFINED,
        VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
        VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
        VK_PIPELINE_STAGE_TRANSFER_BIT,
        0,
        VK_ACCESS_TRANSFER_WRITE_BIT);
    vkCmdCopyBufferToImage(
        commands,
        staging_->buffer_,
        image_->image_,
        VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
        unsigned(copies_.size()),
        copies_.data());
    TransitionColorMips(
        commands,
        image_->image_,
        0,
        image_->mip_levels_,
        VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
        VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
        VK_PIPELINE_STAGE_TRANSFER_BIT,
        VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
        VK_ACCESS_TRANSFER_WRITE_BIT,
        VK_ACCESS_SHADER_READ_BIT);
}

}  // namespace XOS::Nerion::Detail
