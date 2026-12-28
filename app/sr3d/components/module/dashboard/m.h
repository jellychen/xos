/**
 * @file m.h
 * @brief Describe only values which change the displayed model.
 */

#ifndef APP_SR3D_COMPONENTS_MODULE_DASHBOARD_M_H
#define APP_SR3D_COMPONENTS_MODULE_DASHBOARD_M_H

#include "../base/state.h"
#include "app/sr3d/event/trace-viewport.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Share mesh selection and transform tools across the object and render workspaces.
 */
struct ObjectInteraction {
    /**
     * @brief Current editing tool and document selection.
     */
    ViewportTool             tool_     = ViewportTool::SELECT;
    bool                     enabled_  = false;
    bool                     selected_ = false;
    bool                     locked_   = false;
    int                      active_   = 0;
    ScenePages<SceneObject> objects_{{}};
    ObjectIds                selection_;
    /**
     * @brief Use an axis-aligned selection pivot when requested by the inspector.
     */
    bool global_axes_{};
    /** @brief Component selection and display policy for polygon editing. */
    bool                       edit_{};
    int                        domain_{};
    std::vector<std::uint64_t> parts_;
    bool                       show_cage_{};
    bool                       pick_through_{};
    bool                       isolate_{};
    bool                       busy_{};
    MeshHandle                 handle_tool_ = MeshHandle::NONE;
    int                        segments_    = 1;

    /** @brief Zero disables paint capture outside the sculpt workspace. */
    int  brush_radius_    = 0;
    bool invert_          = false;
    std::uint8_t knife_shape_ = 0;
    int  stabilizer_      = 0;
    bool pressure_radius_ = false;
    int  symmetry_        = 0;
    int  brush_index_     = 6;
    int  matcap_          = -1;
    int  mask_shape_      = 0;
    bool mask_through_    = false;
    bool snap_mm_         = false;
    /** @brief Immutable, per-window light authoring snapshot. */
    Lighting lighting_;
    int active_light_ = -1;
    bool render_{};
    int finish_split_{};
    /**
     * @brief Only draw and hit test editor light overlays when requested.
     */
    bool light_guides_ = false;
    /** @brief Use the same quality preset for the viewfinder and still image. */
    bool high_quality_ = false;
    RasterSettings raster_;
    TraceViewport trace_;

    /**
     * @brief Keep selection intact without obscuring a finding with the transform gizmo.
     */
    bool inspecting_ = false;
    /**
     * @brief Apply one relative factor to all three numeric size and scale channels.
     */
    bool scale_linked_ = false;

    /**
     * @brief Retain the verified report while comparing the source and candidate.
     * A null report excludes sculpt remeshing and ordinary mesh edits.
     */
    std::shared_ptr<const Inspection> repair_preview_;
    std::shared_ptr<const RigView> rig_;
    std::optional<SurfaceDraft> surface_;
    SurfaceVersion surface_source_;

    /**
     * @brief Standalone reconstruction layers, selected comparison mode and polygon edges.
     */
    std::shared_ptr<const RemeshPreview> remesh_preview_;
    int  remesh_view_  = 1;
    bool remesh_wire_  = true;

    /** @brief Mesh overlays depend on selection and depth, never the active drag tool. */
    [[nodiscard]] bool SameEditOverlay(const ObjectInteraction& other) const {
        const auto visible = [](const ObjectInteraction& view) {
            return view.show_cage_ || !view.parts_.empty() ||
                   view.handle_tool_ == MeshHandle::LOOP_CUT;
        };
        return edit_ && other.edit_ && !rig_ && !other.rig_ && !surface_ && !other.surface_ &&
               active_ == other.active_ && domain_ == other.domain_ &&
               pick_through_ == other.pick_through_ && show_cage_ == other.show_cage_ &&
               visible(*this) == visible(other) && parts_ == other.parts_;
    }

    /** @brief Measuring an exact model must not enable scene selection or mesh transforms. */
    [[nodiscard]] bool Measuring() const noexcept {
        return tool_ == ViewportTool::MEASURE && !busy_ &&
               (enabled_ || (surface_ && surface_source_ && !surface_->Active() &&
                             !surface_->pending_ && !surface_->InBoolean()));
    }

    /** @brief Keep the traced material unobstructed until a transform tool is chosen. */
    [[nodiscard]] bool MeshHandles() const noexcept {
        return enabled_ && selected_ && !inspecting_ && (!trace_.output_samples_ || tool_ != ViewportTool::SELECT);
    }

    /** @brief Allocate a second GPU surface only for controls above a progressive image. */
    [[nodiscard]] bool TraceGuides() const noexcept {
        return trace_.output_samples_ && light_guides_ &&
               (!lighting_.lamps_.empty() ||
                (MeshHandles() && tool_ != ViewportTool::HAND && tool_ != ViewportTool::MEASURE));
    }

    /**
     * @brief Avoid touching handles when only unrelated UI changes.
     * @param other Requested interaction state.
     * @return Whether the existing guides can be retained.
     */
    bool operator==(const ObjectInteraction& other) const = default;
};

/**
 * @brief Select a camera framing and its registered diagnostic layers.
 */
enum class Framing {
    OBJECT,
    INSPECT,
    DETAIL,
    COMPARE,
    OVERVIEW
};

/**
 * @brief Independent render inputs. No menu, tool or native window dependencies.
 */
struct DashboardDisplay {
    /**
     * @brief View arrangement and overlay registration.
     */
    Framing framing_ = Framing::OBJECT;
    /**
     * @brief Requested projection for free views.
     */
    bool perspective_ = true;
    /**
     * @brief Hide the editable mesh.
     */
    bool hidden_ = false;
    /**
     * @brief Display diagnostic lines.
     */
    bool outline_ = false;
    /**
     * @brief Display the proposed patch.
     */
    bool patch_ = false;
    /**
     * @brief Physical optics for free perspective views. Orthographic magnification is independent.
     */
    CameraLens lens_;
    /** @brief Fraction of perspective distortion, at a constant target-plane span. */
    float perspective_weight_ = 1.f;

    /**
     * @brief Match the optical span used by camera gestures and automatic framing.
     * @param aspect Positive image width divided by height.
     * @return Short side at the default orbit radius in fitted scene units.
     */
    [[nodiscard]] float FrameSpan(float aspect) const noexcept {
        return perspective_ ? lens_.FrameSpan(aspect) : kFrameSpan;
    }

    /**
     * @brief Compare visual inputs before invalidating the rendered surface.
     * @param other Requested configuration.
     * @return Whether the current configuration can be reused.
     */
    bool operator==(const DashboardDisplay& other) const = default;
};

}

#endif
