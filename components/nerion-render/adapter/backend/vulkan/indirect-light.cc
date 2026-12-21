/**
 * @file indirect-light.cc
 * @brief Record Vulkan diffuse rays with one per-slot storage allocation and shared scratch.
 */

#include "indirect-light.h"
#include "screen-scratch.h"
#include "../../frame.h"
#include "../../screen-diffuse-uniforms.h"
#include "../../indirect-history-uniforms.h"
#include "../../../postprocess/pass/emissive-lighting.h"

#include <algorithm>
#include <bit>
#include <cstring>

namespace XOS::Nerion::Detail {
namespace {

/**
 * @brief Select the enabled diffuse stage from an opaque scene.
 * @param frame Recorded submission.
 * @param index Index of the operation in render order.
 * @return Scene draw, or null when this operation does not consume diffuse light.
 */
const DrawPass* IndirectScene(const Frame& frame, std::size_t index) {
    const auto* draw = std::get_if<DrawPass>(&frame.passes_[index]);
    return draw && draw->screen_lighting_ && draw->screen_lighting_->indirect_ ? draw : nullptr;
}

/**
 * @brief Borrow emitter records or use a zero record for screen-only tracing.
 * @param draw Diffuse-enabled opaque scene pass.
 * @return Header followed by emitter and visibility records.
 */
std::span<const glm::vec4> EmitterRecords(const DrawPass& draw) {
    static constexpr glm::vec4 empty{0};
    const auto&                emitters = draw.screen_lighting_->emitters_;
    return emitters ? emitters->Packed() : std::span<const glm::vec4>{&empty, 1};
}

}  // namespace

/**
 * @brief Cache the native pipeline layouts and storage alignment.
 * @param context Vulkan device owner and physical adapter properties.
 */
VulkanIndirectLight::VulkanIndirectLight(const VulkanContext& context)
    : context_(context),
      stages_{
          VulkanCompositePipeline(context.device_, VulkanCompositePipeline::Mode::INDIRECT_GATHER),
          VulkanCompositePipeline(context.device_, VulkanCompositePipeline::Mode::INDIRECT_FILTER),
          VulkanCompositePipeline(
              context.device_,
              VulkanCompositePipeline::Mode::INDIRECT_RESOLVE)} {
    VkPhysicalDeviceProperties properties{};
    vkGetPhysicalDeviceProperties(context.physical_, &properties);
    alignment_ = std::max<std::size_t>(16, properties.limits.minStorageBufferOffsetAlignment);
}

/**
 * @brief Pack matrices and light records into aligned ranges while reusing the frame slot's buffer.
 * @param frame Current submission with opaque scene passes in render order.
 * @param slot Prepared Vulkan frame slot whose fence has completed.
 */
void VulkanIndirectLight::Prepare(const Frame& frame, VulkanFrameSlot& slot) {
    slot.indirect_targets_.clear();
    const auto align = [&](std::size_t bytes) {
        return (bytes + alignment_ - 1) & ~(alignment_ - 1);
    };
    unsigned    count    = 0;
    std::size_t total    = 0;
    bool        temporal = false;
    for (std::size_t op = 0; op < frame.passes_.size(); ++op) {
        if (const auto* draw = IndirectScene(frame, op)) {
            ++count;
            total += align(sizeof(ScreenDiffuseUniforms) + EmitterRecords(*draw).size_bytes());
            if (draw->screen_lighting_->history_) {
                total += align(sizeof(IndirectHistoryUniforms));
                temporal = true;
            }
        }
    }
    if (count == 0) {
        return;
    }
    if (!slot.indirect_data_ || slot.indirect_data_->Bytes().size() < total) {
        slot.indirect_data_ = std::make_unique<VulkanBuffer>(
            context_, std::bit_ceil(total), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
    }
    for (std::size_t stage = 0; stage < stages_.size(); ++stage) {
        auto& sets = slot.indirect_sets_[stage];
        sets.resize(stage == 1 ? count * 2u : count);
        stages_[stage].Prepare(slot.indirect_pools_[stage], slot.indirect_capacity_[stage], sets);
    }
    if (temporal) {
        if (!history_) {
            history_.emplace(context_.device_, VulkanCompositePipeline::Mode::INDIRECT_TEMPORAL);
        }
        auto& sets = slot.indirect_sets_[3];
        sets.resize(count);
        history_->Prepare(slot.indirect_pools_[3], slot.indirect_capacity_[3], sets);
    }

    std::size_t offset     = 0;
    std::size_t reflection = 0;
    const auto  mapped     = slot.indirect_data_->Bytes();
    for (std::size_t op = 0; op < frame.passes_.size(); ++op) {
        const auto* scene = std::get_if<DrawPass>(&frame.passes_[op]);
        const bool  hasReflection =
            scene && scene->screen_lighting_ && scene->screen_lighting_->reflections_;
        const auto opaque =
            hasReflection ? slot.reflection_inputs_[reflection++]->View() : VK_NULL_HANDLE;
        const auto* draw = IndirectScene(frame, op);
        if (!draw) {
            continue;
        }
        const auto                  records  = EmitterRecords(*draw);
        const auto&                 lighting = frame.lighting_[draw->lighting_];
        const ScreenDiffuseUniforms controls{*draw, lighting};
        std::memcpy(mapped.data() + offset, &controls, sizeof(controls));
        std::memcpy(
            mapped.data() + offset + sizeof(controls), records.data(), records.size_bytes());
        const VkDeviceSize           range = sizeof(controls) + records.size_bytes();
        const VkDescriptorBufferInfo data{slot.indirect_data_->buffer_, offset, range};
        offset += align(range);

        auto&           target = *slot.targets_[draw->target_];
        const auto      size   = target.color_.size_;
        const int       stride = static_cast<int>(draw->screen_lighting_->indirect_->downsample_);
        const PixelSize extent{
            (size.width_ + stride - 1) / stride, (size.height_ + stride - 1) / stride};
        const auto targets = AcquireScreenScratch(context_, slot, extent);
        const auto index   = slot.indirect_targets_.size();
        slot.indirect_targets_.push_back(targets);
        targets[0]->PrepareColor(stages_[0].PrepareRaster(true));
        targets[1]->PrepareColor(stages_[1].PrepareRaster(true));
        target.PrepareColor(stages_[2].PrepareRaster(target.hdr_));
        const auto depth    = target.Depth().view_;
        const auto normal   = target.normal_->view_;
        const auto response = target.responses_[true]->view_;
        const auto bind     = [&](unsigned stage, std::size_t binding, VkImageView input) {
            stages_[stage].BindIndirect(
                slot.indirect_sets_[stage][binding], {input, depth, normal, response}, data);
        };
        bind(0, index, opaque ? opaque : target.color_.view_);
        bind(1, index * 2, targets[0]->color_.view_);
        bind(1, index * 2 + 1, targets[1]->color_.view_);
        auto filtered = targets[0]->color_.view_;
        if (const auto& history = draw->screen_lighting_->history_) {
            const IndirectHistoryUniforms uniforms{
                history->previous_projection_,
                controls.clip_to_world_,
                history->previous_eye_weight_,
                {glm::vec3{lighting.camera_}, float(stride)}
            };
            std::memcpy(mapped.data() + offset, &uniforms, sizeof(uniforms));
            const VkDescriptorBufferInfo historyData{
                slot.indirect_data_->buffer_, offset, sizeof(uniforms)};
            offset += align(sizeof(uniforms));
            const auto previous =
                history->previous_ ? slot.targets_[*history->previous_]->color_.view_ : filtered;
            history_->BindIndirect(
                slot.indirect_sets_[3][index], {filtered, depth, normal, previous}, historyData);
            auto& next = *slot.targets_[history->target_];
            next.PrepareColor(history_->PrepareRaster(true));
            filtered = next.color_.view_;
        }
        bind(2, index, filtered);
    }
}

/**
 * @brief Trace diffuse radiance and denoise it without mixing across depth or normal breaks.
 * @param target Scene target supplying radiance and opaque guides.
 * @param slot Scratch targets and descriptors for the recording command buffer.
 * @param index Sequential diffuse pass index.
 * @param guidesSampled Whether SSR already made the guide images readable.
 */
void VulkanIndirectLight::Gather(
    const VulkanSceneTarget& target,
    VulkanFrameSlot&         slot,
    std::size_t              index,
    bool                     guidesSampled) {
    if (!guidesSampled) {
        ScreenColorLayout(slot.commands_, target.normal_->image_, true);
        ScreenColorLayout(slot.commands_, target.responses_[true]->image_, true);
    }
    const auto& pair = slot.indirect_targets_[index];
    const auto  stage =
        [&](unsigned shader, unsigned scratch, std::size_t set, std::array<float, 2> axis) {
            const auto& destination = *pair[scratch];
            ScreenColorLayout(slot.commands_, destination.color_.image_, false);
            stages_[shader].DrawWithControls(
                slot.commands_, destination, axis, slot.indirect_sets_[shader][set]);
            ScreenColorLayout(slot.commands_, destination.color_.image_, true);
        };
    stage(0, 0, index, {0, 0});
    stage(1, 1, index * 2, {1, 0});
    stage(1, 0, index * 2 + 1, {0, 1});
}

/**
 * @brief Write the filtered irradiance and its guides without touching the previous View atlas.
 * @param target Alternate attachment already transitioned to color-output layout.
 * @param slot Recording command buffer and its per-view descriptor sets.
 * @param index Index of this diffuse lighting operation.
 */
void VulkanIndirectLight::Reproject(
    const VulkanSceneTarget& target,
    VulkanFrameSlot&         slot,
    std::size_t              index) {
    constexpr std::array<float, 2> controls{};
    history_->DrawWithControls(slot.commands_, target, controls, slot.indirect_sets_[3][index]);
}

/**
 * @brief Use additive RGB blending so the diffuse term leaves scene coverage unchanged.
 * @param target Scene color attachment in writable color layout.
 * @param slot Current Vulkan frame resources.
 * @param index Sequential diffuse pass index.
 */
void VulkanIndirectLight::Resolve(
    const VulkanSceneTarget& target,
    VulkanFrameSlot&         slot,
    std::size_t              index) {
    constexpr std::array<float, 2> axis{};
    // The additive resolve has its own descriptor family, independent of temporal reprojection.
    stages_.back().DrawWithControls(
        slot.commands_, target, axis, slot.indirect_sets_[stages_.size() - 1][index]);
}

}  // namespace XOS::Nerion::Detail
