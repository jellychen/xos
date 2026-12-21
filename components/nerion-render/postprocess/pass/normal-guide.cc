/**
 * @file normal-guide.cc
 * @brief Replays mesh geometry with the shared normal material for post-processing guides.
 */

#include "normal-guide.h"
#include "../../adapter/frame.h"
#include "../../scene/material/normal.h"

namespace XOS::Nerion::Detail {

/**
 * @brief Record a centered triangle-only normal override, retaining skin and morph data.
 * @param frame Submission that owns the original and overridden draw ranges.
 * @param scene Original draw projected into the requested viewport.
 * @param target Destination color and optional sampled depth attachment.
 * @param clear Background value expected by the consuming effect.
 * @param omitDepthMirrors Whether to exclude depth-fading ground reflectors for SSR.
 */
void AppendNormalGuide(
    Frame&          frame,
    const DrawPass& scene,
    unsigned        target,
    Color           clear,
    bool            omitDepthMirrors) {
    auto guide    = scene;
    guide.target_ = target;
    guide.first_  = frame.draws_.size();
    frame.draws_.reserve(guide.first_ + scene.count_);
    for (std::size_t index = scene.first_; index < scene.first_ + scene.count_; ++index) {
        const auto& item = frame.draws_[index];
        // Only triangle meshes supply normals. Point sprites and native or expanded lines
        // do not participate in the reference geometry override.
        if (!item.environment_background_ && (!omitDepthMirrors || !item.reflection_depth_) &&
            item.geometry_->Topology() == PrimitiveTopology::TRIANGLES &&
            item.geometry_->WideLineSegments().empty() && item.geometry_->PointVertices().empty()) {
            frame.draws_.push_back(
                {.geometry_  = item.geometry_,
                 .material_  = MeshNormalMaterial{},
                 .transform_ = item.transform_,
                 .model_     = item.model_,
                 .pose_      = item.pose_,
                 .range_     = item.range_});
        }
    }
    guide.count_   = frame.draws_.size() - guide.first_;
    guide.shadows_ = nullptr;
    guide.screen_lighting_.reset();
    guide.transmission_start_.reset();
    guide.environment_.reset();
    guide.clear_color_ = clear;
    frame.passes_.emplace_back(guide);
}

}  // namespace XOS::Nerion::Detail
