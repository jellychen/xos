/**
 * @file reflection-history.cc
 * @brief Record a separate correction atlas so reflections never feed back into scene color.
 */

#include "reflection-history.h"
#include "emissive-lighting.h"
#include "../../adapter/frame.h"
#include "../../scene/camera/projection.h"
#include "../../scene/scene.h"
#include "../../view/scene-view.h"

namespace XOS::Nerion::Detail {

/**
 * @brief Keep the last accepted reflection visible until the next update succeeds.
 * @param frame Native target table for the submission.
 * @param draw Opaque pass that traces and reconstructs the reflection.
 * @param view View and its current visibility policy.
 * @param previous Last accepted history when one is available.
 * @return Metadata belonging to the staged reflection when temporal blending is enabled.
 */
std::optional<ReflectionHistory> AppendReflectionHistory(
    Frame&                                  frame,
    DrawPass&                               draw,
    const SceneView&                        view,
    const std::optional<ReflectionHistory>& previous) {
    const auto&     options  = *draw.screen_lighting_->reflections_;
    const auto&     emitters = draw.screen_lighting_->reflection_emitters_;
    const auto&     lighting = frame.lighting_[draw.lighting_];
    const auto      extent   = frame.targets_[draw.target_].size_;
    const int       stride   = static_cast<int>(options.downsample_);
    const PixelSize atlas{
        2 * ((extent.width_ + stride - 1) / stride), (extent.height_ + stride - 1) / stride};
    // Very wide Views can retain the direct reflection path without a doubled attachment.
    if (atlas.width_ > maxFramebufferExtent) {
        return std::nullopt;
    }
    ReflectionHistoryPass pass{.target_ = static_cast<unsigned>(frame.targets_.size())};
    if (options.history_weight_ == 0) {
        frame.targets_.push_back({.size_ = atlas, .hdr_ = true});
        draw.screen_lighting_->reflection_history_ = pass;
        return std::nullopt;
    }
    const auto scene    = view.GetScene().Id();
    const auto layers   = view.Camera().layers_.mask_;
    const bool reusable = previous && previous->spare_.image_ && previous->spare_.size_ == atlas;
    ReflectionHistory next{
        .atlas_ =
            {.size_  = atlas,
                     .image_ = reusable ? previous->spare_.image_ : std::make_shared<const std::byte>(),
                     .hdr_   = true,
                     .initialized_ = reusable},
        .spare_ = previous && previous->atlas_.size_ == atlas ? previous->atlas_ : FrameTarget{},
        .projection_  = lighting.world_to_clip_,
        .eye_         = glm::vec3{lighting.camera_},
        .scene_id_    = scene,
        .layers_      = layers,
        .environment_ = EnvironmentState::Capture(view.GetScene(), false),
        .extent_      = extent,
        .options_     = options,
        .emitters_    = emitters
    };
    frame.targets_.push_back(next.atlas_);
    next.atlas_.initialized_ = true;
    // Strength belongs to the stored signed correction, so changing it must restart history.
    if (previous && previous->scene_id_ == scene && previous->layers_ == layers &&
        previous->environment_ == next.environment_ && previous->extent_ == extent &&
        previous->options_.downsample_ == options.downsample_ &&
        previous->options_.strength_ == options.strength_ &&
        previous->options_.max_distance_ == options.max_distance_ &&
        previous->options_.thickness_ == options.thickness_ &&
        previous->options_.max_steps_ == options.max_steps_ &&
        previous->options_.prefilter_rough_reflections_ == options.prefilter_rough_reflections_ &&
        SameWorldLighting(previous->emitters_.get(), emitters.get())) {
        pass.previous_ = static_cast<unsigned>(frame.targets_.size());
        frame.targets_.push_back(previous->atlas_);
        pass.previous_projection_ = previous->projection_;
        pass.previous_eye_weight_ = {previous->eye_, options.history_weight_};
        // Keep the spatial sequence fixed during camera motion. A settled camera integrates
        // new lobe directions over successive successful updates.
        if (options.prefilter_rough_reflections_ && previous->projection_ == next.projection_) {
            constexpr unsigned kPhaseCount = 64;
            pass.sample_phase_ =
                previous->sample_phase_ >= kPhaseCount ? 1 : previous->sample_phase_ + 1;
        }
    }
    next.sample_phase_                         = pass.sample_phase_;
    draw.screen_lighting_->reflection_history_ = pass;
    return next;
}

}  // namespace XOS::Nerion::Detail
