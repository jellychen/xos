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
    bool preparedComposite = false;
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
        const auto& history = pass->screen_lighting_->reflection_history_;
        auto& traceTarget = history ? *slot.targets_[history->target_] : target;
        traceTarget.PrepareColor(pipeline_.PrepareRaster(traceTarget.hdr_));
        const auto snapshot = slot.reflection_inputs_[index]->View();

        // Environment sampling is skipped when its intensity is zero. The snapshot keeps the
        // descriptor valid in that case, without creating a per-pass fallback image.
        const auto& source      = Texture::ImageSource(pass->environment_);
        const auto* environment = source ? &slot.textures_->OverlayAt(*source) : nullptr;
        const auto envView = pass->environment_target_
            ? slot.targets_[*pass->environment_target_]->color_.view_
            : environment ? environment->image_.view_ : snapshot;
        const auto sampler = environment ? environment->sampler_ : VK_NULL_HANDLE;
        const auto prior = history && history->previous_
            ? slot.targets_[*history->previous_]->color_.view_ : snapshot;
        std::array inputs{
            snapshot, target.Depth().view_, target.normal_->view_, target.responses_[true]->view_,
            envView, prior};
        pipeline_.BindReflection(slot.reflections_[index], inputs, sampler, data);
        if (history) {
            if (!preparedComposite) {
                if (!reconstruction_) {
                    reconstruction_.emplace(
                        context_.device_, VulkanCompositePipeline::Mode::SCREEN_REFLECTION_RESOLVE);
                }
                slot.reflection_composites_.resize(count);
                reconstruction_->Prepare(slot.reflection_composite_pool_,
                    slot.reflection_composite_capacity_, slot.reflection_composites_);
                preparedComposite = true;
            }
            target.PrepareColor(reconstruction_->PrepareRaster(target.hdr_));
            inputs.back() = traceTarget.color_.view_;
            reconstruction_->BindReflection(slot.reflection_composites_[index], inputs, sampler, data);
        }
        ++index;
    }
}

/**
 * @brief Publish opaque guide writes and replace valid screen-space hits without a color copy back.
 * @param guides The opaque View's normal, roughness and material response.
 * @param target Scene target already in writable color layout with sampleable depth.
 * @param slot Active recording command buffer and draw descriptors.
 * @param index Current scene's reflection bindings.
 */
void VulkanScreenReflections::Trace(
    const VulkanSceneTarget& guides,
    const VulkanSceneTarget& target,
    VulkanFrameSlot&         slot,
    std::size_t              index) {
    ScreenColorLayout(slot.commands_, guides.normal_->image_, true);
    ScreenColorLayout(slot.commands_, guides.responses_[true]->image_, true);
    constexpr std::array<float, 2> noPushConstants{};
    pipeline_.DrawWithControls(slot.commands_, target, noPushConstants, slot.reflections_[index]);
}

/**
 * @brief Apply a bilateral reflection resolve while preserving the opaque snapshot's alpha.
 * @param target Full-resolution scene color and matching guides.
 * @param slot Recording frame with the atlas already in sampled layout.
 * @param index Reflection operation index.
 */
void VulkanScreenReflections::Reconstruct(
    const VulkanSceneTarget& target, VulkanFrameSlot& slot, std::size_t index) {
    constexpr std::array<float, 2> noPushConstants{};
    reconstruction_->DrawWithControls(
        slot.commands_, target, noPushConstants, slot.reflection_composites_[index]);
}

}  // namespace XOS::Nerion::Detail
