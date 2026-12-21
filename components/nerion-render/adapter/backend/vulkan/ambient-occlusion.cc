/**
 * @file ambient-occlusion.cc
 * @brief Reuse scratch attachments for Vulkan ambient contact shadows, isolated to each View.
 */

#include "ambient-occlusion.h"
#include "screen-scratch.h"
#include "../../frame.h"

#include <algorithm>

namespace XOS::Nerion::Detail {

/**
 * @brief Set up the three shared fullscreen layout and shader families.
 */
VulkanAmbientOcclusion::VulkanAmbientOcclusion(const VulkanContext& context)
    : context_(context),
      stages_{
          VulkanCompositePipeline(context.device_, VulkanCompositePipeline::Mode::AMBIENT_GATHER),
          VulkanCompositePipeline(context.device_, VulkanCompositePipeline::Mode::AMBIENT_FILTER),
          VulkanCompositePipeline(
              context.device_,
              VulkanCompositePipeline::Mode::AMBIENT_RESOLVE)} {
}

/**
 * @brief Retain descriptors in scene order until the corresponding command buffer completes.
 */
void VulkanAmbientOcclusion::Prepare(const Frame& frame, VulkanFrameSlot& slot) {
    slot.ambient_targets_.clear();
    const auto enabled = [](const auto& operation) -> const DrawPass* {
        const auto* draw = std::get_if<DrawPass>(&operation);
        return draw && draw->screen_lighting_ && draw->screen_lighting_->occlusion_ ? draw
                                                                                    : nullptr;
    };
    const auto count = std::ranges::count_if(frame.passes_, enabled);
    if (count == 0) {
        return;
    }
    for (std::size_t stage = 0; stage < stages_.size(); ++stage) {
        auto& sets = slot.ambient_sets_[stage];
        sets.resize(count);
        stages_[stage].Prepare(slot.ambient_pools_[stage], slot.ambient_capacity_[stage], sets);
    }
    for (const auto& operation : frame.passes_) {
        const auto* draw = enabled(operation);
        if (!draw) {
            continue;
        }
        auto&           target = *slot.targets_[draw->target_];
        const auto      size   = target.color_.size_;
        const auto      stride = static_cast<int>(draw->screen_lighting_->occlusion_->downsample_);
        const PixelSize extent{
            (size.width_ + stride - 1) / stride, (size.height_ + stride - 1) / stride};
        const auto index  = slot.ambient_targets_.size();
        const auto pair   = AcquireScreenScratch(context_, slot, extent);
        auto*      gather = pair[0];
        auto*      filter = pair[1];
        slot.ambient_targets_.push_back(pair);
        gather->PrepareColor(stages_[0].PrepareRaster(true));
        filter->PrepareColor(stages_[1].PrepareRaster(true));
        target.PrepareColor(stages_[2].PrepareRaster(target.hdr_));
        const auto depth  = target.Depth().view_;
        const auto normal = target.normal_->view_;
        const bool fullResponse =
            draw->screen_lighting_->indirect_ || draw->screen_lighting_->reflections_;
        const auto ambient = target.responses_[fullResponse]->view_;
        stages_[0].BindAmbient(slot.ambient_sets_[0][index], {normal, depth, normal, ambient});
        stages_[1].BindAmbient(
            slot.ambient_sets_[1][index], {gather->color_.view_, depth, normal, ambient});
        stages_[2].BindAmbient(
            slot.ambient_sets_[2][index], {filter->color_.view_, depth, normal, ambient});
    }
}

/**
 * @brief Gather, filter and subtract environment light without modifying scene depth or alpha.
 */
void VulkanAmbientOcclusion::Encode(
    const Frame&     frame,
    const DrawPass&  pass,
    VulkanFrameSlot& slot,
    std::size_t      index) {
    const auto& lighting    = frame.lighting_[pass.lighting_];
    const auto& effects     = *pass.screen_lighting_;
    const auto& settings    = *effects.occlusion_;
    const auto& worldToClip = lighting.world_to_clip_;
    const auto  inverse     = glm::inverse(worldToClip);
    const auto  pixelScale =
        0.5f * pass.clip_.height_ *
        glm::length(glm::vec3{worldToClip[0][1], worldToClip[1][1], worldToClip[2][1]});
    std::array<float, 24> controls{};
    for (int column = 0; column < 4; ++column) {
        for (int row = 0; row < 4; ++row) {
            controls[column * 4 + row] = inverse[column][row];
        }
    }
    const std::array parameters{
        effects.near_plane_,
        effects.far_plane_,
        settings.radius_,
        settings.bias_,
        settings.strength_,
        settings.horizon_visibility_ ? -pixelScale : pixelScale,
        float(settings.downsample_),
        lighting.eye_direction_.w};
    std::ranges::copy(parameters, controls.begin() + 16);

    const auto& target = *slot.targets_[pass.target_];
    if (!effects.indirect_ && !effects.reflections_) {
        ScreenColorLayout(slot.commands_, target.normal_->image_, true);
        ScreenColorLayout(slot.commands_, target.responses_[false]->image_, true);
    }
    const auto& scratch = slot.ambient_targets_[index];
    for (std::size_t stage = 0; stage < scratch.size(); ++stage) {
        const auto& destination = *scratch[stage];
        ScreenColorLayout(slot.commands_, destination.color_.image_, false);
        stages_[stage].DrawAmbient(
            slot.commands_, destination, slot.ambient_sets_[stage][index], controls);
        ScreenColorLayout(slot.commands_, destination.color_.image_, true);
    }
    stages_.back().DrawAmbient(slot.commands_, target, slot.ambient_sets_.back()[index], controls);
}

}  // namespace XOS::Nerion::Detail
