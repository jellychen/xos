/**
 * @file repair-copy.cc
 * @brief Commit a verified repair while preserving the entire authored source.
 */

#include "c.h"
#include "../../module/base/mesh-label.h"
#include "app/sr3d/event/scene-focus.h"
#include "components/nerion/scene/geometry.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Commit only the exact surface rechecked by the inspection worker.
 */
void AioController::ApplyRepairCopy() {
    const auto  bus   = events_.lock();
    const auto& state = model_.Get();
    if (!bus || replaying_ || !state.RepairActive() || state.mesh_busy_ || state.project_busy_ ||
        !state.report_ || (!state.report_->complete_ && !state.report_->VerifiedCleanup()) ||
        !state.preview_ ||
        state.report_->candidate_ != state.preview_ || !state.preview_->display_) {
        return;
    }
    const auto verified = state.report_->rechecked_;
    if (!verified || !verified->complete_) {
        return;
    }
    const auto source = state.scene_.Id(SceneKind::OBJECT, state.active_);
    const int  index  = state.scene_.Find(source);
    const auto parts  = Snapshot(true);
    if (index < 0 || parts.size() != 1 || parts.front().pose_.index_ != state.active_) {
        return;
    }

    /*
     * The worker returned local vertices. Keep the root and its affine remainder
     * intact even when the user is comparing against the original on screen.
     */
    auto placement    = std::make_shared<SavedTransform>(parts.front().pose_);
    placement->index_ = int(state.objects_.size());
    ModelImport mesh;
    mesh.name_ = MeshTitle(state, state.scene_.rows_[index]) + " · " + Translate("@repairedSuffix");
    mesh.geometry_  = state.preview_->display_;
    mesh.extents_   = state.preview_->size_;
    mesh.vertices_  = mesh.geometry_->Vertices().size();
    mesh.triangles_ = mesh.geometry_->Indices().size() / 3;

    /*
     * Remember ignores transient previews. Normalize a private snapshot first so
     * undo restores the authored object without resurrecting a repair session.
     */
    auto before = state;
    before.ClearReview();
    auto       checked = before;
    const auto copy    = checked.scene_.Insert(SceneKind::OBJECT, placement->index_);
    if (!copy || !checked.scene_.Move({copy}, source, SceneDrop::AFTER)) {
        return;
    }
    checked.objects_[state.active_].hidden_ = true;
    auto& row      = checked.objects_.emplace_back();
    row.name_      = mesh.name_;
    row.version_   = state.preview_;
    row.vertices_  = mesh.vertices_;
    row.triangles_ = mesh.triangles_;
    row.shading_   = state.objects_[state.active_].shading_;
    row.finishes_  = state.objects_[state.active_].finishes_;
    checked.vertices_ += row.vertices_;
    checked.triangles_ += row.triangles_;
    if (!checked.solo_objects_.empty()) {
        checked.solo_objects_.resize(checked.objects_.size(), true);
    }
    checked.active_           = placement->index_;
    checked.selected_objects_ = {checked.active_};
    checked.scene_extra_.clear();
    checked.active_light_ = -1;
    checked.parts_.clear();
    checked.handle_tool_ = MeshHandle::NONE;
    checked.menu_        = Menu::NONE;
    checked.filter_      = 0;
    checked.expanded_    = true;
    checked.mesh_error_  = false;

    if (!bus->Publish(PrimitiveAdded{mesh})) {
        return;
    }
    if (!bus->Publish(RestoreTransforms{{*placement}})) {
        bus->Publish(TrimDocument{before.objects_.size()});
        return;
    }
    model_.Restore(std::move(checked));
    Remember(std::move(before), std::move(mesh), {}, std::move(placement));

    /*
     * MarkChanged invalidates the source report. Publish the measured destination
     * only after the edit, keeping review metadata out of both history entries.
     */
    checked                   = model_.Get();
    checked.repair_workspace_ = true;
    checked.repair_applied_   = true;
    checked.report_           = verified;
    model_.Restore(std::move(checked));
    view_->Update(model_.Get());
    bus->Publish(SceneFocus{copy});
}

}
