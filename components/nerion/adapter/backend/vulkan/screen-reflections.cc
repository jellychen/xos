/**
 * @file screen-reflections.cc
 * @brief Bind reusable Vulkan snapshots and replace reflective hits after the opaque prefix.
 */

#include "screen-reflections.h"
#include "screen-scratch.h"
#include "../../frame.h"
#include "../../screen-reflection-uniforms.h"

#include <algorithm>
#include <bit>
#include <cstring>

namespace XOS::Nerion::Detail {

/**
 * @brief Cache the descriptor layout and storage stride accepted by the physical adapter.
 * @param context Parent Vulkan device.
 */
VulkanScreenReflections::VulkanScreenReflections(const VulkanContext& context)
    : context_(context),
      pipeline_(context.device_, VulkanCompositePipeline::Mode::SCREEN_REFLECTION) {
    VkPhysicalDeviceProperties properties{};
    vkGetPhysicalDeviceProperties(context.physical_, &properties);
    const auto align = std::max<std::size_t>(16, properties.limits.minStorageBufferOffsetAlignment);
    stride_          = (sizeof(ScreenReflectionUniforms) + align - 1) & ~(align - 1);
}

/**
 * @brief Reuse one descriptor pool and one mapped stream for all reflected scenes in this slot.
 * @param frame Submitted operations and their scene projection snapshots.
 * @param slot Fenced native state with preplanned opaque captures.
 */
void VulkanScreenReflections::Prepare(const Frame& frame, VulkanFrameSlot& slot) {
    const auto count = slot.reflection_inputs_.size();
    if (!count) {
        return;
    }
    const auto capacity = stride_ * count;
    if (!slot.reflection_data_ || slot.reflection_data_->Bytes().size() < capacity) {
        slot.reflection_data_ = std::make_unique<VulkanBuffer>(
            context_, std::bit_ceil(capacity), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
    }
    slot.reflections_.resize(count);
    pipeline_.Prepare(slot.reflection_pool_, slot.reflection_capacity_, slot.reflections_);
    std::size_t index = 0;
    for (const auto& operation : frame.passes_) {
        const auto* pass = std::get_if<DrawPass>(&operation);
        if (!pass || !pass->screen_lighting_ || !pass->screen_lighting_->reflections_) {
            continue;
        }
        const ScreenReflectionUniforms controls{*pass, frame.lighting_[pass->lighting_]};
        const auto                     offset = stride_ * index;
        std::memcpy(slot.reflection_data_->Bytes().data() + offset, &controls, sizeof(controls));
        const VkDescriptorBufferInfo data{slot.reflection_data_->buffer_, offset, sizeof(controls)};
        auto&                        target = *slot.targets_[pass->target_];
        target.PrepareColor(pipeline_.PrepareRaster(target.hdr_));
        const auto snapshot = slot.reflection_inputs_[index]->View();

        // Environment sampling is skipped when its intensity is zero. The snapshot keeps the
        // descriptor valid in that case, without creating a per-pass fallback image.
        const auto& source      = Texture::ImageSource(pass->environment_);
        const auto* environment = source ? &slot.textures_->OverlayAt(*source) : nullptr;
        const auto envView = pass->environment_target_
            ? slot.targets_[*pass->environment_target_]->color_.view_
            : environment ? environment->image_.view_ : snapshot;
        pipeline_.BindReflection(
            slot.reflections_[index],
            {snapshot,
             target.Depth().view_,
             target.normal_->view_,
             target.responses_[true]->view_,
             envView},
            environment ? environment->sampler_ : VK_NULL_HANDLE,
            data);
        ++index;
    }
}

/**
 * @brief Publish opaque guide writes and replace valid screen-space hits without a color copy back.
 * @param target Scene target already in writable color layout with sampleable depth.
 * @param slot Active recording command buffer and draw descriptors.
 * @param index Current scene's reflection bindings.
 */
void VulkanScreenReflections::Resolve(
    const VulkanSceneTarget& target,
    VulkanFrameSlot&         slot,
    std::size_t              index) {
    ScreenColorLayout(slot.commands_, target.normal_->image_, true);
    ScreenColorLayout(slot.commands_, target.responses_[true]->image_, true);
    constexpr std::array<float, 2> noPushConstants{};
    pipeline_.DrawWithControls(slot.commands_, target, noPushConstants, slot.reflections_[index]);
}

}  // namespace XOS::Nerion::Detail
