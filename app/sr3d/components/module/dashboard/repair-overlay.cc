/**
 * @file repair-overlay.cc
 * @brief Display only the surfaces inferred by the validated repair, in object space.
 */

#include "renderer.h"

#include "app/sr3d/model/inspection.h"
#include "app/sr3d/model/repair-diff.h"
#include "components/nerion/renderable/line-2.h"
#include "components/nerion/scene/group.h"
#include "components/nerion/scene/mesh.h"

#include <memory>

namespace XOS::Sr3d::Detail {
namespace {

/**
 * @brief Attach already prepared buffers without remeshing during comparisons.
 * @param diff Immutable buffers for the active document.
 * @param original Show the source footprint in white or candidate fill in blue.
 * @return Detached viewport layer.
 */
std::shared_ptr<Nerion::Group> BuildRepairOverlay(const RepairDiff& diff, bool original) {
    auto layer = std::make_shared<Nerion::Group>();
    if (const auto& patch = original ? diff.source_ : diff.surface_) {
        /*
         * Keep the surface depth test, bias coplanar fragments and leave the mesh
         * depth intact. The underlying studio shading remains visible through the blue fill.
         */

        Nerion::MeshBasicMaterial fill;
        fill.color_ = {.022f, .171f, .672f, 1.f};
        if (original) {
            fill.color_ = {1.f, 1.f, 1.f, 1.f};
        }
        fill.opacity_               = original ? .18f : .76f;
        fill.transparent_           = true;
        fill.depth_write_override_  = false;
        fill.polygon_offset_        = true;
        fill.polygon_offset_factor_ = -1.f;
        fill.polygon_offset_units_  = -1.f;
        layer->CreateChild<Nerion::Mesh>(patch, Nerion::MeshMaterial(fill))->render_order_ = 1;
    }
    /*
     * A slim antialiased rim distinguishes the new boundary at low contrast.
     * Its width stays constant as the camera moves in for inspection.
     */
    if (const auto& boundary = diff.rim_) {
        Nerion::LineMaterial rim;
        rim.color_ = {.30f, .61f, 1.f, 1.f};
        if (original) {
            rim.color_ = {1.f, 1.f, 1.f, 1.f};
        }
        rim.width_                                                      = original ? 2.1f : 1.35f;
        rim.antialias_                                                  = true;
        rim.transparent_                                                = true;
        rim.depth_write_                                                = false;
        rim.polygon_offset_                                             = true;
        rim.polygon_offset_factor_                                      = -1.f;
        rim.polygon_offset_units_                                       = -2.f;
        layer->CreateChild<Nerion::Line2>(boundary, rim)->render_order_ = 2;
    }
    return layer;
}

}

/**
 * @brief Detach and release the transient layer even if the candidate was just committed.
 */
void DashboardRenderer::ClearRepairOverlay() {
    if (repair_overlay_) {
        repair_overlay_->Remove();
        repair_overlay_.reset();
    }
}

/**
 * @brief Mount the preview after a geometry swap without touching the document's materials.
 * @param input New interaction snapshot with the optional repair report.
 */
void DashboardRenderer::UpdateRepairOverlay(const ObjectInteraction& input) {
    const auto& report = input.repair_preview_;
    if (!report || !report->candidate_ || !report->difference_ || input.render_ || input.edit_ ||
        std::size_t(input.active_) >= entries_.size()) {
        ClearRepairOverlay();
        return;
    }
    const bool original = entries_[input.active_].version_ != report->candidate_;
    if (input_.repair_preview_ != report || input_.active_ != input.active_ ||
        repair_original_ != original) {
        ClearRepairOverlay();
        repair_original_ = original;
    }

    /*
     * Inherit the display child's residual shear as well as the object transform.
     * Add is idempotent and adopts the group when a comparison rebuilds the mesh.
     */
    if (!repair_overlay_) {
        repair_overlay_ = BuildRepairOverlay(*report->difference_, original);
    }
    if (repair_overlay_) {
        entries_[input.active_].root_->Children().front()->Add(repair_overlay_);
    }
}

}
