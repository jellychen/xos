/**
 * @file volume-cache.cc
 * @brief Vulkan scalar field resource preparation and instanced ray dispatch.
 */

#include "volume-cache.h"

#include <algorithm>
#include <array>
#include <cstring>

namespace XOS::Nerion::Detail {

/**
 * @brief Query optional filtering and image limits before window surface selection.
 * @param context Instance whose physical device may still be undecided.
 * @return Conservative extent shared by possible devices, or zero on unsupported hardware.
 */
int VulkanVolumeCache::MaxExtent(const VulkanContext& context) noexcept {
    std::array<VkPhysicalDevice, 16> devices{context.physical_};
    unsigned                         count = 1;
    if (!context.physical_) {
        count = unsigned(devices.size());
        if (vkEnumeratePhysicalDevices(context.instance_, &count, devices.data()) != VK_SUCCESS ||
            !count) {
            return 0;
        }
    }
    unsigned extent = 16384;
    for (unsigned i = 0; i < count; ++i) {
        for (auto format :
             {VK_FORMAT_R8_UNORM, VK_FORMAT_R32_SFLOAT, VK_FORMAT_R32G32B32A32_SFLOAT}) {
            VkFormatProperties features{};
            vkGetPhysicalDeviceFormatProperties(devices[i], format, &features);
            VkImageFormatProperties properties{};
            const bool              ramp = format == VK_FORMAT_R32G32B32A32_SFLOAT;
            if (!(features.optimalTilingFeatures &
                  VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT) ||
                vkGetPhysicalDeviceImageFormatProperties(
                    devices[i],
                    format,
                    ramp ? VK_IMAGE_TYPE_2D : VK_IMAGE_TYPE_3D,
                    VK_IMAGE_TILING_OPTIMAL,
                    VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
                    0,
                    &properties) != VK_SUCCESS) {
                return 0;
            }
            const auto& size = properties.maxExtent;
            if (!ramp) {
                extent = std::min({extent, size.width, size.height, size.depth});
            } else if (size.width < 4096 || properties.maxMipLevels < 13) {
                return 0;
            }
        }
    }
    return int(extent);
}

/**
 * @brief Keep clipping and camera descriptors compatible with the scene at set two.
 * @param context Parent device.
 * @param texture Existing layout occupying the unused material set.
 * @param lighting Camera and clipping descriptor layout.
 */
VulkanVolumeCache::VulkanVolumeCache(
    const VulkanContext&  context,
    VkDescriptorSetLayout texture,
    VkDescriptorSetLayout lighting)
    : context_(context) {
    constexpr auto visible     = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
    constexpr auto textureType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    constexpr VkDescriptorSetLayoutBinding entries[] = {
        {0, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1,                      visible, nullptr},
        {1,                       textureType, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
        {2,                       textureType, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr}
    };
    const VkDescriptorSetLayoutCreateInfo info{
        .sType        = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
        .bindingCount = 3,
        .pBindings    = entries};
    const auto device = context.device_;
    try {
        CheckVulkan(
            vkCreateDescriptorSetLayout(device, &info, nullptr, &bindings_),
            "Creating Vulkan volume bindings");
        const VkDescriptorSetLayout      sets[] = {bindings_, texture, lighting};
        const VkPipelineLayoutCreateInfo layout{
            .sType          = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
            .setLayoutCount = 3,
            .pSetLayouts    = sets};
        CheckVulkan(
            vkCreatePipelineLayout(device, &layout, nullptr, &layout_),
            "Creating Vulkan volume layout");
        for (unsigned i = 0; i < 2; ++i) {
            const auto                filter = i ? VK_FILTER_LINEAR : VK_FILTER_NEAREST;
            const VkSamplerCreateInfo sampler{
                .sType        = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO,
                .magFilter    = filter,
                .minFilter    = filter,
                .mipmapMode   = i ? VK_SAMPLER_MIPMAP_MODE_LINEAR : VK_SAMPLER_MIPMAP_MODE_NEAREST,
                .addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
                .addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
                .addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
                .maxLod       = VK_LOD_CLAMP_NONE};
            CheckVulkan(
                vkCreateSampler(device, &sampler, nullptr, &samplers_[i]),
                "Creating Vulkan volume sampler");
        }
    } catch (...) {
        Reset();
        throw;
    }
}

/**
 * @brief Release native resources after pending frames have completed.
 */
VulkanVolumeCache::~VulkanVolumeCache() {
    Reset();
}

/**
 * @brief Vulkan accepts null handles when construction has only partially succeeded.
 */
void VulkanVolumeCache::Reset() noexcept {
    for (auto sampler : samplers_) {
        vkDestroySampler(context_.device_, sampler, nullptr);
    }
    vkDestroyPipelineLayout(context_.device_, layout_, nullptr);
    vkDestroyDescriptorSetLayout(context_.device_, bindings_, nullptr);
}

/**
 * @brief Pending slots keep independent references to every submitted native resource.
 */
void VulkanVolumeCache::Collect() {
    const auto expired = [](const auto& entry) { return entry.first.expired(); };
    std::erase_if(fields_, expired);
    std::erase_if(ramps_, expired);
    std::erase_if(placements_, expired);
}

/**
 * @brief Record copies once per immutable input and retain the upload until fence retirement.
 * @param commands Transfer destination command stream.
 * @param frame Current frame slot.
 * @param packet Frozen volume settings and data.
 */
void VulkanVolumeCache::Upload(
    VkCommandBuffer                          commands,
    VulkanVolumeFrame&                       frame,
    const std::shared_ptr<const VolumeDraw>& packet) {
    const auto prepare = [&](auto& image, bool ramp) {
        if (!image) {
            image = std::make_shared<VulkanVolumeTexture>(context_, *packet, ramp);
        }
        /*
         * Several views may share a grid within one submission. Re-record
         * an abandoned upload but never transition an image twice in one frame.
         */
        if (image->staging_ && std::ranges::find(frame.pending_, image) == frame.pending_.end()) {
            frame.pending_.push_back(image);
            frame.uploads_.push_back(image->staging_);
            image->Encode(commands);
        }
    };
    prepare(fields_[packet->samples_], false);
    prepare(ramps_[packet], true);
    auto& buffer = placements_[packet];
    if (!buffer) {
        const auto bytes = packet->transforms_.size() * sizeof(Matrix);
        buffer = std::make_shared<VulkanBuffer>(context_, bytes, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT);
        std::memcpy(buffer->Bytes().data(), packet->transforms_.data(), bytes);
    }
}

/**
 * @brief Reuse descriptors for unchanged packets while updating camera data independently.
 * @param commands Active graphics stream.
 * @param frame Current slot after completion of its previous submission.
 * @param packet Frozen node state.
 * @param clip Shifted node-to-clip transform.
 * @param size Full camera raster in pixels.
 */
void VulkanVolumeCache::Draw(
    VkCommandBuffer                          commands,
    VulkanVolumeFrame&                       frame,
    const std::shared_ptr<const VolumeDraw>& packet,
    const Matrix&                            clip,
    PixelSize                                size) {
    if (packet->transforms_.empty() || glm::determinant(glm::dmat4(clip)) == 0) {
        return;
    }
    const auto             device = context_.device_;
    constexpr VkDeviceSize bytes  = sizeof(Matrix) * 4;
    if (frame.used_ == frame.bindings_.size()) {
        auto entry     = std::make_unique<VulkanVolumeBinding>();
        entry->device_ = device;
        entry->camera_ =
            std::make_unique<VulkanBuffer>(context_, bytes, VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT);
        constexpr VkDescriptorPoolSize sizes[] = {
            {        VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1},
            {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 2}
        };
        const VkDescriptorPoolCreateInfo pool{
            .sType         = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
            .maxSets       = 1,
            .poolSizeCount = 2,
            .pPoolSizes    = sizes};
        CheckVulkan(
            vkCreateDescriptorPool(device, &pool, nullptr, &entry->pool_),
            "Creating Vulkan volume descriptor pool");
        const VkDescriptorSetAllocateInfo allocate{
            .sType              = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
            .descriptorPool     = entry->pool_,
            .descriptorSetCount = 1,
            .pSetLayouts        = &bindings_};
        CheckVulkan(
            vkAllocateDescriptorSets(device, &allocate, &entry->set_),
            "Allocating Vulkan volume descriptors");
        frame.bindings_.push_back(std::move(entry));
    }
    auto& record = *frame.bindings_[frame.used_++];
    if (record.owner_.lock() != packet) {
        record.field_      = fields_.at(packet->samples_);
        record.ramp_       = ramps_.at(packet);
        record.placements_ = placements_.at(packet);
        const VkDescriptorBufferInfo camera{record.camera_->buffer_, 0, bytes};
        const VkDescriptorImageInfo  field{
            samplers_[unsigned(packet->settings_.z != 0)],
            record.field_->image_->view_,
            VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        const VkDescriptorImageInfo ramp{
            samplers_[1], record.ramp_->image_->view_, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        VkWriteDescriptorSet writes[3]{};
        for (unsigned i = 0; i < 3; ++i) {
            auto& binding           = writes[i];
            binding.sType           = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
            binding.dstSet          = record.set_;
            binding.dstBinding      = i;
            binding.descriptorCount = 1;
            binding.descriptorType =
                i ? VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER : VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
        }
        writes[0].pBufferInfo = &camera;
        writes[1].pImageInfo  = &field;
        writes[2].pImageInfo  = &ramp;
        vkUpdateDescriptorSets(device, 3, writes, 0, nullptr);
        record.owner_ = packet;
    }

    /*
     * Derive a ray before rounding the inverse to preserve subpixel accuracy
     * for small instances far from the eye. The fourth matrix packs four vec4s.
     */
    const auto inv = glm::inverse(glm::dmat4(clip));
    Matrix     direction{0};
    for (int i : {0, 1, 3}) {
        direction[i] = inv[2] * inv[i].w - inv[i] * inv[2].w;
    }
    const Matrix controls{
        {2.f / size.width_, 2.f / size.height_, packet->range_.y, packet->range_.z},
        {packet->offset_, packet->range_.x},
        {packet->span_, packet->colors_.empty() ? 0.f : float(packet->colors_[0].size())},
        {float(packet->settings_.y), float(packet->settings_.w), 0, 0}
    };
    const Matrix constants[] = {clip, Matrix(inv), direction, controls};
    std::memcpy(record.camera_->Bytes().data(), constants, bytes);
    constexpr VkDeviceSize offset = 0;
    vkCmdBindDescriptorSets(
        commands, VK_PIPELINE_BIND_POINT_GRAPHICS, layout_, 0, 1, &record.set_, 0, nullptr);
    vkCmdBindVertexBuffers(commands, 0, 1, &record.placements_->buffer_, &offset);
    vkCmdDraw(commands, 4, unsigned(packet->transforms_.size() / 2), 0, 0);
}

}  // namespace XOS::Nerion::Detail
