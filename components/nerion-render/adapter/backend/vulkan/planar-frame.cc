/**
 * @file planar-frame.cc
 * @brief Prepare image descriptors for depth-tested mirror meshes.
 */

#include "planar-frame.h"
#include "context.h"
#include "scene-target.h"
#include "../../frame.h"

#include <algorithm>
#include <bit>
#include <cstddef>

namespace XOS::Nerion::Detail {

/**
 * @brief Use linear, edge-clamped sampling for the reflected color target.
 * @param device Device owning the sampler and all later descriptor sets.
 */
VulkanPlanarFrame::VulkanPlanarFrame(VkDevice device) : device_(device) {
    const VkSamplerCreateInfo info{
        .sType        = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO,
        .magFilter    = VK_FILTER_LINEAR,
        .minFilter    = VK_FILTER_LINEAR,
        .addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
        .addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
        .addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE};
    CheckVulkan(
        vkCreateSampler(device_, &info, nullptr, &sampler_), "Creating Vulkan mirror sampler");
    auto nearest      = info;
    nearest.minFilter = VK_FILTER_NEAREST;
    nearest.magFilter = VK_FILTER_NEAREST;
    const auto result = vkCreateSampler(device_, &nearest, nullptr, &depth_sampler_);
    if (result != VK_SUCCESS) {
        vkDestroySampler(device_, sampler_, nullptr);
        CheckVulkan(result, "Creating Vulkan mirror depth sampler");
    }
}

/**
 * @brief Release descriptors and their associated sampler after use on the GPU.
 */
VulkanPlanarFrame::~VulkanPlanarFrame() {
    vkDestroyDescriptorPool(device_, pool_, nullptr);
    vkDestroySampler(device_, sampler_, nullptr);
    vkDestroySampler(device_, depth_sampler_, nullptr);
}

/**
 * @brief Prepare one sampled-image descriptor per reflected color attachment.
 * @param frame Frame containing references from mirror draw packets.
 * @param targets Native attachment resources prepared for the submission.
 * @param layout Textured mesh layout compatible with the selected pipeline.
 * @param depthLayout Layout for a capture with a distinct depth texture.
 */
void VulkanPlanarFrame::Prepare(
    const Frame&                                        frame,
    std::span<const std::shared_ptr<VulkanSceneTarget>> targets,
    VkDescriptorSetLayout                               layout,
    VkDescriptorSetLayout                               depthLayout) {
    sets_.assign(targets.size(), VK_NULL_HANDLE);
    captures_.clear();
    for (const auto& draw : frame.draws_) {
        if (draw.reflection_) {
            captures_.push_back(*draw.reflection_);
        }
    }
    std::ranges::sort(captures_);
    captures_.erase(std::ranges::unique(captures_).begin(), captures_.end());
    const auto count = static_cast<unsigned>(captures_.size());
    if (count == 0) {
        return;
    }
    required_layouts_.clear();
    required_layouts_.reserve(count);
    for (const auto target : captures_) {
        required_layouts_.push_back(frame.targets_[target].sample_depth_ ? depthLayout : layout);
    }

    /*
     * A signaled slot can keep its native sets when the layout sequence matches.
     * A resize can replace the attachment views without changing this sequence.
     */
    if (required_layouts_ != layouts_) {
        if (count > capacity_) {
            const unsigned             grown = std::bit_ceil(count);
            const VkDescriptorPoolSize size{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 2 * grown};
            const VkDescriptorPoolCreateInfo info{
                .sType         = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
                .maxSets       = grown,
                .poolSizeCount = 1,
                .pPoolSizes    = &size};
            VkDescriptorPool pool;
            CheckVulkan(
                vkCreateDescriptorPool(device_, &info, nullptr, &pool),
                "Creating Vulkan mirror descriptor pool");
            vkDestroyDescriptorPool(device_, pool_, nullptr);
            pool_     = pool;
            capacity_ = grown;
        } else {
            CheckVulkan(
                vkResetDescriptorPool(device_, pool_, 0), "Resetting Vulkan mirror descriptors");
        }
        /*
         * Publish the new layout only after its sets exist. On failure the next
         * submission will retry allocation instead of using invalid cached sets.
         */
        layouts_.clear();
        descriptors_.resize(count);
        const VkDescriptorSetAllocateInfo allocate{
            .sType              = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
            .descriptorPool     = pool_,
            .descriptorSetCount = count,
            .pSetLayouts        = required_layouts_.data()};
        CheckVulkan(
            vkAllocateDescriptorSets(device_, &allocate, descriptors_.data()),
            "Allocating Vulkan mirror descriptors");
        layouts_.swap(required_layouts_);
    }

    /*
     * Reserve storage before taking addresses so a depth binding cannot invalidate
     * a previous color binding. Rebind all views so replaced targets are safe.
     */
    image_infos_.clear();
    writes_.clear();
    const auto writeCapacity = std::size_t{2} * count;
    image_infos_.reserve(writeCapacity);
    writes_.reserve(writeCapacity);
    const auto queue = [&](VkDescriptorSet set, unsigned binding, VkDescriptorImageInfo image) {
        image_infos_.push_back(image);
        writes_.push_back(
            {.sType           = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
             .dstSet          = set,
             .dstBinding      = binding,
             .descriptorCount = 1,
             .descriptorType  = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
             .pImageInfo      = &image_infos_.back()});
    };
    for (unsigned i = 0; i < count; ++i) {
        const auto target = captures_[i];
        const auto set    = descriptors_[i];
        queue(
            set,
            0,
            {sampler_, targets[target]->color_.view_, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL});
        if (frame.targets_[target].sample_depth_) {
            queue(
                set,
                1,
                {depth_sampler_,
                 targets[target]->Depth().view_,
                 VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL});
        }
        sets_[target] = set;
    }
    vkUpdateDescriptorSets(
        device_, static_cast<unsigned>(writes_.size()), writes_.data(), 0, nullptr);
}

}  // namespace XOS::Nerion::Detail
