/**
 * @file indirect-history.cc
 * @brief Bind the previous per-View atlas and stage its alternate attachment for writing.
 */

#include "indirect-history.h"
#include "emissive-lighting.h"
#include "../../adapter/frame.h"
#include "../../scene/camera/projection.h"
#include "../../scene/scene.h"
#include "../../view/scene-view.h"

namespace XOS::Nerion::Detail {

/**
 * @brief Preserve the last accepted irradiance until a new screen-space resolve finishes.
 * @param frame Submission owning the GPU attachments.
 * @param draw Opaque scene that will gather and resolve the diffuse contribution.
 * @param view Source scene and layer mask of the current update.
 * @param previous Published View history, if this View has been rendered before.
 * @return Staged metadata for the next accepted View image.
 */
IndirectHistory AppendIndirectHistory(
    Frame&                                frame,
    DrawPass&                             draw,
    const SceneView&                      view,
    const std::optional<IndirectHistory>& previous) {
    const auto&     options  = *draw.screen_lighting_->indirect_;
    const auto&     emitters = draw.screen_lighting_->emitters_;
    const auto&     lighting = frame.lighting_[draw.lighting_];
    const auto      extent   = frame.targets_[draw.target_].size_;
    const int       stride   = static_cast<int>(options.downsample_);
    const PixelSize atlas{
        2 * ((extent.width_ + stride - 1) / stride), (extent.height_ + stride - 1) / stride};
    const auto layers      = view.Camera().layers_.mask_;
    const auto sceneId     = view.GetScene().Id();
    const auto environment = EnvironmentState::Capture(view.GetScene(), false);

    // A world-space blocker or light can change irradiance while the receiving depth and normal
    // stay valid. Reject that history, but keep the two atlas attachments for the next samples.
    const bool compatible =
        previous && previous->extent_ == extent && previous->scene_id_ == sceneId &&
        previous->environment_ == environment && previous->layers_ == layers &&
        previous->options_.downsample_ == options.downsample_ &&
        previous->options_.max_distance_ == options.max_distance_ &&
        previous->options_.thickness_ == options.thickness_ &&
        previous->options_.mesh_emitters_ == options.mesh_emitters_ &&
        previous->options_.world_diffuse_bounces_ == options.world_diffuse_bounces_ &&
        previous->options_.refine_world_diffuse_patches_ == options.refine_world_diffuse_patches_ &&
        previous->options_.screen_diffuse_multibounce_ == options.screen_diffuse_multibounce_ &&
        SameWorldDiffuseLighting(previous->emitters_.get(), emitters.get());
    const bool      reuse = previous && previous->spare_.image_ && previous->spare_.size_ == atlas;
    IndirectHistory next{
        .atlas_ =
            {.size_        = atlas,
                     .image_       = reuse ? previous->spare_.image_ : std::make_shared<const std::byte>(),
                     .hdr_         = true,
                     .initialized_ = reuse},
        .spare_ = previous && previous->atlas_.size_ == atlas ? previous->atlas_ : FrameTarget{},
        .projection_  = lighting.world_to_clip_,
        .eye_         = glm::vec3{lighting.camera_},
        .scene_id_    = sceneId,
        .layers_      = layers,
        .environment_ = environment,
        .options_     = options,
        .extent_      = extent,
        .emitters_    = emitters
    };

    IndirectHistoryPass stage{.target_ = static_cast<unsigned>(frame.targets_.size())};
    frame.targets_.push_back(next.atlas_);
    next.atlas_.initialized_ = true;
    if (compatible) {
        stage.previous_ = static_cast<unsigned>(frame.targets_.size());
        frame.targets_.push_back(previous->atlas_);
        stage.previous_projection_ = previous->projection_;
        stage.previous_eye_weight_ = {previous->eye_, options.history_weight_};
        /*
         * A fixed camera would otherwise accumulate identical rays on every update.
         * A coprime stride visits all 64 rotations before repeating. Keep the first
         * frame and moving-camera sequence spatially stable during reprojection.
         */
        if (previous->projection_ == next.projection_) {
            next.sample_phase_  = (previous->sample_phase_ + 39u) % 64u;
            stage.ray_rotation_ = float(next.sample_phase_) / 64.0f;
        }
    }
    draw.screen_lighting_->history_ = stage;
    return next;
}

}  // namespace XOS::Nerion::Detail
