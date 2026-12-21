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
#include <span>

namespace XOS::Nerion::Detail {
namespace {

/**
 * @brief Borrow the optional records that follow a reflected scene's parameter block.
 * @param draw Opaque pass whose reflection settings were accepted by the compositor.
 * @return Emitter and blocker records, or an empty span when the trace stays screen-only.
 */
std::span<const glm::vec4> WorldReflectionRecords(const DrawPass& draw) noexcept {
    const auto& emitters = draw.screen_lighting_->reflection_emitters_;
    return emitters ? emitters->Packed() : std::span<const glm::vec4>{};
}

}  // namespace

/**
 * @brief Cache the descriptor layout and storage stride accepted by the physical adapter.
 * @param context Parent Vulkan device.
 */
VulkanScreenReflections::VulkanScreenReflections(const VulkanContext& context)
    : context_(context),
      pipeline_(context.device_, VulkanCompositePipeline::Mode::SCREEN_REFLECTION) {
    VkPhysicalDeviceProperties properties{};
    vkGetPhysicalDeviceProperties(context.physical_, &properties);
    alignment_ = std::max<std::size_t>(16, properties.limits.minStorageBufferOffsetAlignment);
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
    // Pack optional geometry immediately after its controls. Screen-only Views reserve only
    // their uniform prefix, and every descriptor starts at a native aligned offset.
    const auto alignedSize = [&](std::size_t bytes) {
        return (bytes + alignment_ - 1) & ~(alignment_ - 1);
    };
    std::size_t capacity = 0;
    for (const auto& operation : frame.passes_) {
        const auto* pass = std::get_if<DrawPass>(&operation);
        if (pass && pass->screen_lighting_ && pass->screen_lighting_->reflections_) {
            capacity += alignedSize(
                sizeof(ScreenReflectionUniforms) + WorldReflectionRecords(*pass).size_bytes());
        }
    }
    if (!slot.reflection_data_ || slot.reflection_data_->Bytes().size() < capacity) {
        slot.reflection_data_ = std::make_unique<VulkanBuffer>(
            context_, std::bit_ceil(capacity), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
    }
    slot.reflections_.resize(count);
    pipeline_.Prepare(slot.reflection_pool_, slot.reflection_capacity_, slot.reflections_);
    bool        preparedComposite = false;
    std::size_t index             = 0;
    std::size_t offset            = 0;
    for (const auto& operation : frame.passes_) {
        const auto* pass = std::get_if<DrawPass>(&operation);
        if (!pass || !pass->screen_lighting_ || !pass->screen_lighting_->reflections_) {
            continue;
        }
        const ScreenReflectionUniforms controls{*pass, frame.lighting_[pass->lighting_]};
        const auto                     records = WorldReflectionRecords(*pass);
        const auto                     bytes   = sizeof(controls) + records.size_bytes();
        auto*                          mapped  = slot.reflection_data_->Bytes().data() + offset;
        std::memcpy(mapped, &controls, sizeof(controls));
        if (!records.empty()) {
            std::memcpy(mapped + sizeof(controls), records.data(), records.size_bytes());
        }
        const VkDescriptorBufferInfo data{slot.reflection_data_->buffer_, offset, bytes};
        offset += alignedSize(bytes);
        auto&       target      = *slot.targets_[pass->target_];
        const auto& history     = pass->screen_lighting_->reflection_history_;
        auto&       traceTarget = history ? *slot.targets_[history->target_] : target;
        traceTarget.PrepareColor(pipeline_.PrepareRaster(traceTarget.hdr_));
        const auto snapshot = slot.reflection_inputs_[index]->View();

        // Environment sampling is skipped when its intensity is zero. The snapshot keeps the
        // descriptor valid in that case, without creating a per-pass fallback image.
        const auto& source      = Texture::ImageSource(pass->environment_);
        const auto* environment = source ? &slot.textures_->OverlayAt(*source) : nullptr;
        const auto  envView     = pass->environment_target_
                                      ? slot.targets_[*pass->environment_target_]->color_.view_
                                  : environment ? environment->image_.view_
                                                : snapshot;
        const auto  sampler     = environment ? environment->sampler_ : VK_NULL_HANDLE;
        const auto  prior       = history && history->previous_
                                      ? slot.targets_[*history->previous_]->color_.view_
                                      : snapshot;
        std::array  inputs{
            snapshot,
            target.Depth().view_,
            target.normal_->view_,
            target.responses_[true]->view_,
            envView,
            prior};
        pipeline_.BindReflection(slot.reflections_[index], inputs, sampler, data);
        if (history) {
            if (!preparedComposite) {
                if (!reconstruction_) {
                    reconstruction_.emplace(
                        context_.device_, VulkanCompositePipeline::Mode::SCREEN_REFLECTION_RESOLVE);
                }
                slot.reflection_composites_.resize(count);
                reconstruction_->Prepare(
                    slot.reflection_composite_pool_,
                    slot.reflection_composite_capacity_,
                    slot.reflection_composites_);
                preparedComposite = true;
            }
            target.PrepareColor(reconstruction_->PrepareRaster(target.hdr_));
            inputs.back() = traceTarget.color_.view_;
            reconstruction_->BindReflection(
                slot.reflection_composites_[index], inputs, sampler, data);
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
    const VulkanSceneTarget& target,
    VulkanFrameSlot&         slot,
    std::size_t              index) {
    constexpr std::array<float, 2> noPushConstants{};
    reconstruction_->DrawWithControls(
        slot.commands_, target, noPushConstants, slot.reflection_composites_[index]);
}

}  // namespace XOS::Nerion::Detail
