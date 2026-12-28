/**
 * @file shading.cc
 * @brief Connect document settings, live angle gestures and the renderer's display geometry.
 */

#include "renderer.h"

#include "shading-queue.h"
#include "app/sr3d/event/shading-preview.h"
#include "app/sr3d/model/sculpt-tiles.h"
#include "components/nerion/scene/mesh.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Use the same cached surface for all slider samples, including cancellation.
 * @param events This dashboard's document bus.
 */
void DashboardRenderer::BindShadingEvents(const std::shared_ptr<WindowEvents>& events) {
    shading_preview_ = events->Subscribe<ShadingPreview>([this](const ShadingPreview& edit) {
        if (input_.active_ != edit.active_ || input_.render_ || input_.edit_ || input_.busy_ ||
            input_.brush_radius_ || !input_.enabled_ ||
            (edit.angle_ && (*edit.angle_ < 0 || *edit.angle_ > SurfaceShading::kMaximum))) {
            return;
        }
        bool changed = false;
        for (int id : input_.selection_) {
            const auto i = static_cast<std::size_t>(id);
            if (i >= entries_.size() || i >= input_.objects_.size()) {
                continue;
            }
            const auto& object = std::as_const(input_).objects_[i];
            if (!object.reference_ && !object.locked_ && object.shading_.automatic_) {
                changed |= Shade(
                    entries_[i],
                    edit.angle_.value_or(object.shading_.angle_),
                    true,
                    edit.angle_.has_value());
            }
        }
        if (changed) {
            Invalidate();
        }
    });
    shading_ready_   = events->Subscribe<ShadingReady>([this](const ShadingReady& ready) {
        const auto target = ready.target_.lock();
        if (!target || !target->Present(ready.angle_, ready.result_, ready.gesture_)) {
            return;
        }
        if (input_.render_ && input_.finish_split_) {
            // The secondary material preview must reference the same geometry as its parent.
            UpdateComparison(0);
            UpdateComparison(input_.finish_split_);
        }
        Invalidate();
    });
}

/**
 * @brief Preserve sculpt normals during a stroke and the unsplit control mesh during editing.
 * @param entry Retained document geometry.
 * @param index Object id in the current immutable snapshot.
 * @param input New interaction state.
 */
void DashboardRenderer::SyncShading(
    Entry&                   entry,
    std::size_t              index,
    const ObjectInteraction& input) {
    const auto& item = input.objects_[index];
    if (item.reference_ || (item.version_ && item.version_->surface_) || ((input.rig_ || input.edit_ || input.brush_radius_ || input.matcap_ >= 0) &&
                            index == std::size_t(input.active_))) {
        entry.shading_.reset();
        return;
    }
    const bool selected = input.selection_.contains(int(index));
    Shade(entry, item.shading_.Key(), selected);
}

/**
 * @brief Avoid geometry allocations for flat imports. Schedule expensive splits outside the UI.
 * @param entry Retained object with its current evaluated geometry.
 * @param angle Tenths of degrees or -1 for flat shading.
 * @param selected Retain adjacency only during active editing.
 * @param dragging Accept intermediate samples while the same gesture is still active.
 * @return True for a synchronous visual change.
 */
bool DashboardRenderer::Shade(Entry& entry, int angle, bool selected, bool dragging) {
    const bool flatSource =
        entry.version_ ? !entry.version_->smooth_ && !entry.version_->tiles_ : bool(entry.source_);
    if (angle < 0 && flatSource) {
        const bool changed = bool(entry.shading_);
        entry.shading_.reset();
        return changed;
    }
    if (!entry.shading_) {
        if (entry.root_->Children().empty()) {
            return false;
        }
        const auto tiles = entry.version_ ? entry.version_->tiles_ : nullptr;
        entry.shading_   = std::make_shared<ShadedSurface>(
            entry.root_->Children().front(), tiles ? tiles->layout_ : nullptr);
    }
    const auto& display = entry.shading_;
    display->RetainCache(selected);
    const auto plan = display->Request(angle, dragging);
    if (!plan) {
        return false;
    }
    // Small primitives need no thread handoff. A revision never switches evaluation threads.
    constexpr std::size_t kImmediateTriangles = 8192;
    if (display->Triangles() <= kImmediateTriangles) {
        return display->Present(angle, plan->Evaluate(angle));
    }
    if (!shading_queue_) {
        shading_queue_ = std::make_shared<ShadingQueue>();
    }
    shading_queue_->Submit(display, plan, events_);
    return false;
}

}
