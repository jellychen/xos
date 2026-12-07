/**
 * @file lod-history.cc
 * @brief Resolves automatic detail using the current View's history and camera.
 */

#include "lod-history.h"
#include "camera/projection.h"
#include "lod.h"

namespace XOS::Nerion::Detail {

/**
 * @brief Record the scene and camera for which this View is about to paint.
 * @param scene Scene whose LOD nodes are traversed.
 * @param camera Current camera, including camera changes on the convenience render path.
 */
void LodHistory::Begin(const Scene& scene, const Camera& camera) noexcept {
    scene_  = &scene;
    camera_ = &camera;
}

/**
 * @brief Publish a successful paint's selection changes without allocating new history entries.
 * @param staged History populated while planning the successful paint.
 */
void LodHistory::Accept(LodHistory&& staged) noexcept {
    // A replacement scene or camera starts its own history rather than inheriting old distance.
    if (scene_ != staged.scene_ || camera_ != staged.camera_) {
        *this = std::move(staged);
        return;
    }
    std::erase_if(selections_, [](const auto& entry) { return entry.first.expired(); });
    // Update existing nodes; merge transfers ownership of any new map nodes.
    for (const auto& [node, selection] : staged.selections_) {
        if (const auto old = selections_.find(node); old != selections_.end()) {
            old->second = selection;
        }
    }
    selections_.merge(staged.selections_);
}

/**
 * @brief Choose the render level for this single camera without changing authored visibility.
 * @param lod Nonempty set of detail alternatives.
 * @param origin Position in the same world coordinates as the camera.
 * @param camera Current scene camera.
 * @param eye Camera eye resolved in world space once for this draw.
 * @param match Whether the LOD node enables automatic evaluation in this camera's layers.
 * @param previous Accepted state from the View's previous paint.
 * @return Borrowed selected subtree root, or null while no selection has been made.
 */
const Object3D* LodHistory::Select(
    const LOD&        lod,
    Vec3              origin,
    const Camera&     camera,
    Vec3              eye,
    bool              match,
    const LodHistory& previous) {
    // A singleton needs no history. A manual level seeds hysteresis if auto-update resumes.
    if (lod.levels_.size() == 1) {
        return lod.levels_.front().object_;
    }
    auto index = lod.manual_level_;
    if (lod.auto_update_ && previous.camera_ == &camera && previous.scene_ == scene_) {
        const auto last = previous.selections_.find(lod.state_key_);
        // Level edits invalidate the saved ordinal without prolonging the LOD node's lifetime.
        if (last != previous.selections_.end() && last->second.first == lod.revision_) {
            index = last->second.second;
        }
    }
    if (lod.auto_update_ && match) {
        index = lod.SelectIndex(
            LOD::CameraDistance(eye, origin, camera.Zoom()), index.value_or(0), !index);
    }
    if (lod.auto_update_ && !index) {
        // A camera outside the LOD's layers cannot initialize a selection. Children still use
        // their own layers and authored visibility until the LOD is evaluated.
        return nullptr;
    }
    // Stage the result with the new image. Failed submissions leave the previous choice intact.
    const auto selected = index.value_or(0);
    selections_.emplace(lod.state_key_, std::pair{lod.revision_, selected});
    return lod.levels_[selected].object_;
}

}  // namespace XOS::Nerion::Detail
