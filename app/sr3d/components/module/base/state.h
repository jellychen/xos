/**
 * @file state.h
 * @brief Provide immutable inputs to the workspace slots.
 */

#ifndef APP_SR3D_COMPONENTS_MODULE_BASE_STATE_H
#define APP_SR3D_COMPONENTS_MODULE_BASE_STATE_H

#include "app/sr3d/model/simulation.h"
#include "app/sr3d/model/object-ids.h"
#include "brush-profile.h"
#include "../surface/m.h"
#include "app/sr3d/model/render-tier.h"
#include "app/sr3d/model/raster-settings.h"
#include "app/sr3d/model/project-camera.h"
#include "app/sr3d/model/lighting.h"
#include "app/sr3d/model/mesh-version.h"
#include "app/sr3d/model/inspection.h"
#include "app/sr3d/model/repair-plan.h"
#include "app/sr3d/model/remesh-preview.h"
#include <chrono>
#include <algorithm>
#include "app/sr3d/model/primitive.h"
#include <optional>
#include <memory>
#include <array>
#include <vector>
#include <set>
#include <cstdint>
#include <string>

#include "scene-object.h"
#include "app/sr3d/model/scene-outline.h"

namespace XOS::Sr3d::Detail {

/** @brief Mutually exclusive tools that replace the transform gizmo. */
enum class MeshHandle {
    NONE,
    EXTRUDE,
    INSET,
    BEVEL,
    ROUND,
    LOOP_CUT,
    KNIFE
};

/**
 * @brief Top-level workspaces in selector order.
 */
enum class Mode {
    /**
     * @brief Select object.
     */
    OBJECT,
    /**
     * @brief Select edit.
     */
    EDIT,
    /**
     * @brief Select sculpt.
     */
    SCULPT,
    /**
     * @brief Select render.
     */
    RENDER,
};
/**
 * @brief Stable tool command values independent of their placement on the rail.
 */
enum class ViewportTool {
    /** @brief Select a scene item. */
    SELECT,
    /** @brief Change object position. */
    MOVE,
    /** @brief Change object rotation. */
    ROTATE,
    /** @brief Change object scale. */
    SCALE,
    /** @brief Inspect a distance. */
    MEASURE,
    /** @brief Pan the view in its current image plane. */
    HAND,
};

/**
 * @brief The repair journey belongs to object mode.
 */
enum class Page {
    /**
     * @brief Present the ordered inspection or reinspection tasks.
     */
    SCAN,
    /**
     * @brief Select object.
     */
    OBJECT,
    /**
     * @brief Select inspect.
     */
    INSPECT,
    /**
     * @brief Select advanced.
     */
    ADVANCED,
    /**
     * @brief Select compare.
     */
    COMPARE,
    /**
     * @brief Select print.
     */
    PRINT,
};

/**
 * @brief Preserve the authored projection while locating or comparing repairs.
 * @param page Active workflow.
 * @return True for free inspection of the model.
 */
[[nodiscard]] constexpr bool CanOrbit(Page page) noexcept {
    return page == Page::OBJECT || page == Page::PRINT;
}

/**
 * @brief One transient popup may own input at a time.
 * @details The model, anchor lookup and popup builder are separate translation units.
 *          Keep their identifiers stable when inserting new menu types.
 */
enum class Menu {
    NONE          = 0,
    MODE          = 1,
    LANGUAGE      = 2,
    THEME         = 3,
    APP           = 4,
    DOCUMENT      = 5,
    IMPORT_SOURCE = 6,
    ADD           = 7,
    LIGHT         = 8,
    LAMP_TINT     = 9,
    AMBIENT_TINT  = 10,
    SELECT        = 11,
    ALIGN         = 12,
    FILTER        = 13,
    FINISH_LIST   = 14,
    FINISH_TINT   = 15,
    FINISH_MAP    = 16,
    EDIT_MORE     = 17,
};

/**
 * @brief One document snapshot. Only the owning activity writes these values.
 */
struct State {
    /**
     * @brief Active slot provider.
     */
    Mode mode_ = Mode::OBJECT;
    SurfaceDraft surface_;

    [[nodiscard]] bool HasSurface() const noexcept {
        return active_ >= 0 && size_t(active_) < objects_.size() && objects_[active_].version_ &&
               bool(objects_[active_].version_->surface_);
    }
    [[nodiscard]] bool SurfaceEditing() const noexcept { return mode_ == Mode::EDIT && HasSurface(); }
    [[nodiscard]] bool MeshEditing() const noexcept { return mode_ == Mode::EDIT && !HasSurface(); }
    /** @brief A non-null snapshot isolates the active object until Apply or Cancel. */
    std::shared_ptr<const struct RigView> rig_;
    /**
     * @brief Committed document identity and measured geometry.
     */
    std::string    filename_;
    std::string    mesh_name_;
    std::uintmax_t file_bytes_ = 0;
    std::size_t    vertices_   = 0;
    std::size_t    triangles_  = 0;
    /**
     * @brief Transient state independent of the last valid document.
     */
    bool importing_     = false;
    bool import_failed_ = false;
    /**
     * @brief Object workflow page.
     */
    Page page_ = Page::OBJECT;
    /**
     * @brief Page to restore after comparison.
     */
    Page source_ = Page::INSPECT;
    /**
     * @brief Visible popup.
     */
    Menu menu_ = Menu::NONE;
    /**
     * @brief Use client title controls.
     */
    bool client_chrome_ = false;
    /**
     * @brief Right edge of visible native title buttons in logical points.
     */
    float caption_inset_ = 0;
    /**
     * @brief Move secondary controls to the inspector on narrow windows.
     */
    bool compact_ = false;
    /** @brief Available menu span between the two inner margins. */
    float edit_width_ = 800;

    /**
     * @brief View-only polygon corner count for imported meshes without an edit version.
     */
    std::size_t source_corners_ = 0;
    /**
     * @brief Respect the native reduced motion preference.
     */
    bool animate_ = true;
    /**
     * @brief Use perspective outside registered diagnostic overlays.
     */
    bool perspective_ = true;
    /**
     * @brief Preserve physical optics across projection and workspace changes.
     */
    CameraLens lens_;

    [[nodiscard]] bool ViewPerspective() const noexcept {
        return SurfaceEditing() ? surface_.view_.perspective_.value_or(perspective_) : perspective_;
    }

    [[nodiscard]] bool RecordOrbit() const noexcept { return !rig_ && !SurfaceEditing(); }

    [[nodiscard]] CameraLens ViewLens() const noexcept {
        return SurfaceEditing() ? surface_.view_.lens_.value_or(lens_) : lens_;
    }

    /**
     * @brief Capture optical settings independently of transient navigation gestures.
     * @return Project data suitable for a worker or a history comparison.
     */
    [[nodiscard]] ProjectCamera SavedCamera() const noexcept {
        return {lens_, perspective_};
    }
    /**
     * @brief Scene collection expansion.
     */
    bool expanded_ = true;
    SceneOutline scene_ = SceneOutline::Flat(1, 0);
    /** @brief Folder, light and hidden-row selections do not enter the viewport transformer. */
    std::set<SceneId> scene_extra_;
    /**
     * @brief Document roots in insertion order and the current inspector target.
     */
    ScenePages<SceneObject> objects_{{}};
    int                      active_ = 0;
    /**
     * @brief Single-selection orientation. Groups always use the world frame.
     */
    bool  global_axes_    = false;
    /**
     * @brief Preserve the aspect ratio of size and scale edits in the current tab.
     */
    bool scale_linked_ = false;
    float primitive_span_ = 160.f;

    /**
     * @brief Whether the bundled repair illustration and sample export are relevant.
     * @return True only for the unextended sample.
     */
    [[nodiscard]] bool SampleOnly() const noexcept {
        return filename_.empty() && objects_.size() == 1 && !objects_[0].reference_ &&
               objects_[0].kind_ < 0 &&
               objects_[0].name_.empty() && !objects_[0].version_;
    }

    /** @brief The original sample is the only unnamed, non-primitive source. */
    [[nodiscard]] bool SampleRoot() const noexcept {
        return !objects_.empty() && objects_[0].name_.empty() && objects_[0].kind_ < 0;
    }

    /**
     * @brief Selected document indices. The active item remains a valid fallback on a miss.
     */
    ObjectIds selected_objects_{0};

    /** @brief Independent of later picks. Empty means normal viewing. */
    std::vector<bool> solo_objects_;

    /** @brief Object isolation supports groups independently of edit or sculpt isolation. */
    [[nodiscard]] bool ObjectSolo() const noexcept {
        return mode_ == Mode::OBJECT && !solo_objects_.empty();
    }

    /** @brief Determine temporary exclusion independently of saved visibility. */
    [[nodiscard]] bool Excluded(int index) const noexcept {
        if (ObjectSolo()) {
            return index < 0 || std::size_t(index) >= solo_objects_.size() || !solo_objects_[index];
        }
        return Isolated() && index != active_;
    }

    /** @brief Resolve the same visibility for rendering, picking and visible export. */
    [[nodiscard]] bool Visible(int index) const noexcept {
        return index >= 0 && std::size_t(index) < objects_.size() && !objects_[index].hidden_ &&
               !Excluded(index);
    }

    /** @brief Locked roots remain visible but cannot join a batch edit. */
    [[nodiscard]] bool Movable(int index) const noexcept {
        return Visible(index) && !objects_[index].locked_;
    }

    /** @brief Distinguish an empty view from a view with locked objects only. */
    [[nodiscard]] bool HasVisibleObjects() const noexcept {
        for (int i = 0; i < static_cast<int>(objects_.size()); ++i) {
            if (Visible(i)) {
                return true;
            }
        }
        return false;
    }

    /** @brief Both workspaces use the same free camera and document selection. */
    [[nodiscard]] bool ObjectViewport() const noexcept {
        return !rig_ && page_ == Page::OBJECT && (mode_ == Mode::OBJECT || mode_ == Mode::RENDER);
    }

    /** @brief Keep document replacement and modal operations exclusive. */
    [[nodiscard]] bool ViewportIdle() const noexcept {
        return !mesh_busy_ && !auditing_ && !preview_ && !importing_ && !project_busy_;
    }

    [[nodiscard]] bool ViewportReady() const noexcept {
        return ObjectViewport() && ViewportIdle();
    }

    /** @brief Local surface optics do not unlock scene transforms or lights. */
    [[nodiscard]] bool LensReady() const noexcept {
        return ViewPerspective() && !rig_ && page_ == Page::OBJECT && ViewportIdle() &&
               (mode_ == Mode::RENDER || SurfaceEditing());
    }

    /** @brief Restrict structural changes to the object workspace. */
    [[nodiscard]] bool ObjectReady() const noexcept {
        return mode_ == Mode::OBJECT && ViewportReady();
    }

    /**
     * @brief Test eligibility for single-object operations.
     * @return True for exactly one selected document root.
     */
    [[nodiscard]] bool Single() const noexcept {
        return selected_objects_.size() == 1 && scene_extra_.empty();
    }

    /** @brief Lights, reference images and collection rows never have polygon normals. */
    [[nodiscard]] bool MeshSelection() const noexcept {
        return mode_ == Mode::OBJECT && scene_extra_.empty() &&
               selected_objects_.contains(active_) &&
               std::ranges::all_of(selected_objects_, [this](int id) {
                   return id >= 0 && std::size_t(id) < objects_.size() && !objects_[id].reference_;
               });
    }

    /** @brief A locked mesh prevents a partial edit to the selection. */
    [[nodiscard]] bool CanShadeSelection() const noexcept {
        return ObjectReady() && MeshSelection() &&
               std::ranges::all_of(selected_objects_, [this](int id) { return Movable(id); });
    }

    /** @brief A stable visible mesh set is needed to freeze the output snapshot. */
    [[nodiscard]] bool CanExport() const noexcept {
        if (mesh_busy_ || importing_ || project_busy_ || preview_) {
            return false;
        }
        for (int i = 0; i < static_cast<int>(objects_.size()); ++i) {
            if (!objects_[i].reference_ && Visible(i)) {
                return true;
            }
        }
        return false;
    }

    /** @brief Check whether any document root can be picked. */
    [[nodiscard]] bool HasMovableObjects() const noexcept {
        for (int i = 0; i < static_cast<int>(objects_.size()); ++i) {
            if (Movable(i)) {
                return true;
            }
        }
        return false;
    }

    /** @brief Ensure the header label matches the next selection action. */
    [[nodiscard]] bool AllMovableSelected() const noexcept {
        if (selected_objects_.empty()) {
            return false;
        }
        auto cursor = selected_objects_.begin();
        for (int i = 0; i < static_cast<int>(objects_.size()); ++i) {
            if (!Movable(i)) {
                continue;
            }
            if (cursor == selected_objects_.end() || *cursor != i) {
                return false;
            }
            ++cursor;
        }
        return cursor == selected_objects_.end();
    }

    /** @brief Validate the whole batch so a mixed selection cannot be partially removed. */
    [[nodiscard]] bool CanRemoveSelection() const noexcept {
        return ObjectReady() && !selected_objects_.empty() &&
               std::ranges::all_of(selected_objects_, [this](int i) { return Movable(i); });
    }

    /**
     * @brief Show the sample reinspection result.
     */
    bool repaired_ = false;
    /**
     * @brief Current sample inspection pass in manifold, closure, intersection order.
     */
    int pass_ = 0;
    /**
     * @brief Recheck the proposed copy before committing the demonstration.
     */
    bool rechecking_ = false;
    /**
     * @brief Compare the example hole at close range instead of the complete model.
     */
    bool compare_detail_ = false;
    /**
     * @brief Show registered defect lines.
     */
    bool outline_ = true;
    /**
     * @brief Show the proposed patch.
     */
    bool patch_ = true;
    /**
     * @brief Keep fine details.
     */
    bool detail_ = true;
    /**
     * @brief Retain the original mesh.
     */
    bool original_ = true;
    /**
     * @brief Preserve boundary vertices.
     */
    bool lock_ = true;
    /**
     * @brief Target edge length in hundredths of a millimeter.
     */
    int length_ = 250;
    /**
     * @brief Smoothing percent.
     */
    int smooth_ = 60;
    /**
     * @brief Smoothing passes.
     */
    int passes_ = 4;
    /**
     * @brief Focused defect index.
     */
    int issue_ = 1;
    /**
     * @brief Scene filter index.
     */
    int filter_ = 0;
    /**
     * @brief Vertex, edge or face selection.
     */
    int selection_ = 0;
    /** @brief Armed drag operation. Geometry changes only on a handle drag. */
    MeshHandle handle_tool_ = MeshHandle::NONE;
    /** @brief Number of equal chord strips used by the edge profile. */
    int bevel_segments_ = 1;

    /** @brief Edge width remains adjustable until explicit confirmation. */
    [[nodiscard]] bool ProfileActive() const {
        return selection_ == 1 &&
               (handle_tool_ == MeshHandle::BEVEL || handle_tool_ == MeshHandle::ROUND);
    }

    /**
     * @brief Selected topology operation.
     */
    int operation_ = 0;
    /** @brief Sorted component ids for the active domain only. */
    std::vector<std::uint64_t> parts_;
    /** @brief Local edit axis, mirror source side, thousandths of a millimeter and weld preset. */
    int  axis_      = 0;
    bool positive_  = true;
    /** @brief Free path, circle or regular polygon. Counts are independent per window. */
    std::uint8_t knife_shape_ = 0;
    std::uint8_t knife_sides_ = 6;
    std::uint8_t knife_segments_ = 48;
    int  distance_  = 1000;
    int  tolerance_ = 1;
    /** @brief The source cage remains editable until an explicit mirror application. */
    int                                mirror_level_ = 0;
    bool                               mirror_pending_ = false;
    std::shared_ptr<const MeshVersion> mirror_view_;

    /** @brief The mirror controls replace the paged operator strip during a draft. */
    [[nodiscard]] bool Mirroring() const noexcept {
        return MeshEditing() && operation_ == -1;
    }
    /** @brief Preview and worker state never becomes a history item. */
    std::shared_ptr<const Inspection>  report_;
    Reconstruction                     reconstruction_;
    std::shared_ptr<const MeshVersion> preview_;
    bool                               cap_open_         = false;
    bool                               auditing_         = false;
    bool                               repairing_        = false;
    bool                               repair_failed_    = false;
    bool                               preview_original_ = false;
    bool                               project_busy_     = false;
    bool                               project_dirty_    = false;
    std::string                        file_status_;
    std::string                        project_name_;

    /** @brief Keep the requested post-sculpt report visible even on short windows. */
    bool sculpt_review_ = false;

    /**
     * @brief Keep repair on the selected document tab, independent of the four editing modes.
     */
    bool repair_workspace_ = false;
    /**
     * @brief Local scope is transient and belongs only to the current source report.
     */
    RepairPlan repair_plan_;

    /**
     * @brief Return the selected hole or a sentinel that cannot select a different hole.
     */
    [[nodiscard]] std::size_t ActiveOpening() const noexcept {
        return finding_row_ == 1 ? finding_index_ : std::size_t(-1);
    }

    /**
     * @brief Count the verified openings affected by the current local preview request.
     * @return Zero when no eligible geometry is selected.
     */
    [[nodiscard]] std::size_t PatchCount() const noexcept {
        if (!report_ || !report_->CanPatch()) {
            return 0;
        }
        if (repair_plan_.scope_ == RepairPlan::Scope::CURRENT) {
            return ActiveOpening() < report_->openings_ ? 1 : 0;
        }
        std::size_t count = 0;
        const auto sites = report_->Sites(1);
        for (std::size_t i = 0; i < sites.size(); ++i) {
            count += repair_plan_.Includes(i, ActiveOpening(), sites[i].diameter_);
        }
        return count;
    }

    /**
     * @brief Distinguish a verified replacement from an initially clean source.
     */
    bool repair_applied_ = false;
    /**
     * @brief Prefer a reversible duplicate for the next repair in this document.
     */
    bool keep_repair_source_ = true;

    /**
     * @brief Preserve partially inspected inputs and protected authored geometry.
     * @return True when only a baked duplicate can safely receive the candidate.
     */
    [[nodiscard]] bool RepairRequiresCopy() const noexcept {
        if (!CanEdit()) {
            return false;
        }
        const auto& item    = objects_[active_];
        const auto& version = item.version_;
        return (report_ && report_->CanCleanCollapsed()) ||
            item.generator_ || (version && (version->level_ || version->levels_ ||
            version->tiles_ || version->sculpt_ || version->text_ ||
            (version->cage_ && version->cage_->channels_)));
    }

    /**
     * @brief Only a single editable object can own the temporary repair workspace.
     * @return True while the object is being inspected, previewed or reviewed.
     */
    [[nodiscard]] bool RepairActive() const noexcept {
        return repair_workspace_ && mode_ == Mode::OBJECT && page_ == Page::OBJECT && CanEdit();
    }

    /**
     * @brief Leave the task without changing geometry or invalidating a verified report.
     */
    void LeaveRepair() noexcept {
        LeaveFinding();
        repair_plan_ = {};
        repair_workspace_ = false;
        repair_applied_   = false;
        sculpt_review_    = false;
    }

    /**
     * @brief Temporary navigation within one report, never serialized or stored in undo.
     */
    int         finding_row_   = -1;
    std::size_t finding_index_ = 0;

    /**
     * @brief Borrow the active guides only for the original visible mesh.
     * @return A checked set, empty if this inspection no longer owns the viewport.
     */
    [[nodiscard]] std::span<const InspectionSite> Findings() const noexcept {
        if (!report_ || !ObjectReady() || !CanEdit()) {
            return {};
        }
        const auto sites = report_->Sites(finding_row_);
        return finding_index_ < sites.size() ? sites : std::span<const InspectionSite>{};
    }

    /**
     * @brief Forget the transient cursor before a worker replaces the mesh or report.
     */
    void LeaveFinding() noexcept {
        finding_row_   = -1;
        finding_index_ = 0;
    }

    /**
     * @brief Independent object-mode options and transient presentation for this window.
     */
    RemeshSettings remesh_settings_;
    bool           object_remesh_ = false;
    /** @brief Pending conversion and failure belong to the active selection only. */
    bool converting_solid_ = false;
    bool solid_failed_     = false;
    bool           remesh_wire_   = true;
    int            remesh_view_   = 1;
    int            remesh_split_  = 500;
    std::chrono::steady_clock::time_point remesh_started_{};

    /**
     * @brief Keep protected authored objects out of destructive reconstruction.
     * @return True for one editable mesh with no live generator or modifier.
     */
    [[nodiscard]] bool CanRemeshObject() const noexcept {
        if (mode_ != Mode::OBJECT || !ObjectViewport() || !CanEdit() || RepairActive() ||
            HasSurface() || LampSelected() || HasSculptLevels()) {
            return false;
        }
        const auto& item = objects_[active_];
        const auto& mesh = item.version_;
        return !item.generator_ && (!mesh || (!mesh->level_ && !mesh->rig_ && !mesh->text_));
    }

    /**
     * @brief Release all derived data when the source selection changes.
     */
    void ClearReview() {
        solid_failed_ = false;
        object_remesh_ = false;
        remesh_started_ = {};
        LeaveRepair();
        report_.reset();
        reconstruction_ = {};
        preview_.reset();
        auditing_ = repairing_ = repair_failed_ = preview_original_ = false;
        cap_open_                                                   = false;
    }

    bool mesh_busy_  = false;
    bool mesh_error_ = false;
    /** @brief Distinguish a failed subdivision from a component selection error. */
    bool subdivision_failed_ = false;

    /** @brief Keep the source mesh available for inspection after a failed evaluation. */
    [[nodiscard]] bool CanInspectSubdivision() const noexcept {
        return mesh_error_ && subdivision_failed_ && MeshEditing() && CanEdit() &&
               !Mirroring() && ViewportIdle();
    }
    /** @brief Restrict the edit viewport without changing per-object visibility. */
    bool isolate_   = false;
    bool show_cage_ = true;
    /** @brief Select through geometry independently of perspective or orthographic projection. */
    bool pick_through_ = false;
    /** @brief Preserve the sculpting visibility preference across mode switches. */
    bool sculpt_isolate_ = true;

    /** @brief Resolve isolation once for the viewport and scene tree. */
    [[nodiscard]] bool Isolated() const noexcept {
        return mode_ == Mode::SCULPT ? sculpt_isolate_ : SurfaceEditing() ? surface_.isolate_ : MeshEditing() && isolate_;
    }

    /**
     * @brief Check edit eligibility for both shortcuts and menu items.
     * @return True for one visible and unlocked object.
     */
    [[nodiscard]] bool CanEdit() const noexcept {
        return Single() && selected_objects_.contains(active_) && Movable(active_) &&
               !objects_[active_].reference_ && !importing_;
    }

    /** @brief Only offer the voxel inspector on an editable, unprotected surface. */
    [[nodiscard]] bool CanReviewVoxels() const noexcept {
        return ObjectReady() && CanEdit() && report_ && report_->partial_ &&
               !objects_[active_].generator_ && !HasSculptLevels();
    }

    /** @brief Topology changes require an explicitly applied sculpt stack. */
    [[nodiscard]] bool HasSculptLevels() const noexcept {
        return active_ >= 0 && size_t(active_) < objects_.size() && objects_[active_].version_ &&
               bool(objects_[active_].version_->levels_);
    }

    /**
     * @brief Selected sculpt tool.
     */
    std::array<BrushProfile, kBrushes.size()> profiles_      = DefaultBrushProfiles();
    bool                                      surface_only_  = true;
    bool                                      lock_boundary_ = false;
    int                                       brush_         = 6;
    bool                                      adaptive_      = false;
    bool                                      invert_brush_  = false;
    /**
     * @brief Document-wide sculpt radius in pixels, shared by all tools.
     */
    int radius_ = 72;
    /**
     * @brief Document-wide sculpt strength in percent before pressure modulation.
     */
    int strength_ = 50;
    /**
     * @brief Distance between stamps in percent.
     */
    int spacing_ = profiles_[brush_].spacing_;
    /**
     * @brief Edge falloff in percent.
     */
    int falloff_ = 55;

    int  stabilizer_        = 0;
    int  density_           = 25;
    bool pressure_strength_ = profiles_[brush_].pressure_strength_;
    bool pressure_radius_   = false;

    [[nodiscard]] bool PaintBrush() const {
        return brush_ == 39 || (brush_ >= 44 && brush_ <= 49);
    }

    int  paint_color_  = 0x4f96eb;
    int  paint_group_  = 1;
    bool channel_busy_ = false;

    /**
     * @brief Borrow the smoothing profile while retaining the active stroke's stabilization.
     */
    void TemporarySmooth() {
        if (brush_ != 0) {
            /*
             * Preserve the existing cursor path when Shift changes the stroke kernel.
             */
            const auto lag    = stabilizer_;
            profiles_[brush_] = CurrentProfile();
            brush_            = 0;
            LoadProfile(profiles_[0]);
            stabilizer_ = lag;
        }
    }

    /** @brief Temporary smoothing and masks do not evict a recent brush. */
    std::array<int, 3> recent_brushes_{-1, -1, -1};

    /**
     * @brief Capture the active tool's settings before switching presets.
     * @return Only values owned by the tool.
     */
    [[nodiscard]] BrushProfile CurrentProfile() const noexcept {
        return {
            spacing_,
            falloff_,
            invert_brush_,
            surface_only_,
            lock_boundary_,
            adaptive_,
            stabilizer_,
            density_,
            pressure_strength_,
            pressure_radius_};
    }

    /**
     * @brief Apply the tool settings without changing shared sculpt controls.
     * @param profile Stored or default preferences of the destination tool.
     */
    void LoadProfile(const BrushProfile& profile) noexcept {
        spacing_           = profile.spacing_;
        falloff_           = profile.falloff_;
        invert_brush_      = profile.invert_;
        surface_only_      = profile.surface_only_;
        lock_boundary_     = profile.lock_boundary_;
        adaptive_          = profile.adaptive_;
        stabilizer_        = profile.stabilizer_;
        density_           = profile.density_;
        pressure_strength_ = profile.pressure_strength_;
        pressure_radius_   = profile.pressure_radius_;
    }

    /** @brief Restore the last parameters for a rail tool. */
    void ChooseBrush(int value) {
        if (value < 0 || value >= int(profiles_.size()) || value == brush_) {
            return;
        }
        const int previous = brush_ == 37 ? return_brush_ : brush_;
        if (value == 37) {
            return_brush_ = brush_;
        } else if (value != previous) {
            std::array<int, 3> next{previous, -1, -1};
            size_t             count = 1;
            for (const int index : recent_brushes_) {
                if (index >= 0 && index != value && index != previous && count < next.size()) {
                    next[count++] = index;
                }
            }
            recent_brushes_ = next;
        }
        profiles_[brush_] = CurrentProfile();
        brush_            = value;
        LoadProfile(profiles_[brush_]);
    }

    /** @brief Only expose stroke commands while a brush can target the selected mesh. */
    [[nodiscard]] bool SculptSurface() const noexcept {
        return mode_ == Mode::SCULPT && CanEdit() && !objects_[active_].generator_ && !preview_ &&
               !remesh_;
    }

    /** @brief One caption for the first frame, held Shift and its release. */
    [[nodiscard]] std::string StrokeLabel(bool smooth = false) const {
        if (!smooth && brush_ == 37 && mask_shape_ != 0) {
            return invert_brush_ ? "@maskSubtract" : "@maskAdd";
        }
        return "@brush" + std::to_string(smooth ? 0 : brush_);
    }

    /** @brief The first usable brush is also the B shortcut target. */
    [[nodiscard]] int PreviousBrush() const noexcept {
        for (const int index : recent_brushes_) {
            if (index >= 0 && (index != 17 || !HasSculptLevels())) {
                return index;
            }
        }
        return -1;
    }

    /**
     * @brief Bit mask of active mirror axes.
     */
    int symmetry_ = 0;
    /** @brief Per-document sculpt display and tool preferences. */
    int  matcap_       = 0;
    int  mask_shape_   = 0;
    bool mask_through_ = false;
    int  return_brush_ = 6;
    /**
     * @brief Brush region index.
     */
    int mask_ = 0;
    /**
     * @brief Voxel resolution index.
     */
    int  voxel_       = 3;
    bool voxel_solid_ = false;
    /**
     * @brief Show the reconstruction preview controls.
     */
    bool remesh_ = false;
    /**
     * @brief Material, environment, active renderer or camera panel, respectively.
     */
    int tab_ = 0;
    /** @brief Transient material editor controls, never stored in geometry history. */
    std::optional<FinishKind> finish_library_;
    int map_channel_ = -1;
    /** @brief A color well and a texture menu can target different channels. */
    Channel tint_channel_ = Channel::COLOR;
    int finish_split_ = 0;
    bool eyedropper_ = false;
    std::shared_ptr<const Finish> copied_finish_;
    [[nodiscard]] const Finish& Surface() const {
        return objects_.at(active_).finishes_.Current();
    }
    /** @brief Resolve the same per-object material for hover and acceptance. */
    [[nodiscard]] Finish PresetCandidate(int index) const {
        const auto& book = objects_.at(active_).finishes_;
        const auto kind = finish_library_.value_or(book.active_);
        const auto& saved = book.choices_[int(kind)];
        if (saved && saved->preset_ == index) {
            return *saved;
        }
        return Recipe(kind, index);
    }
    [[nodiscard]] bool CanFinish() const {
        return mode_ == Mode::RENDER && page_ == Page::OBJECT && scene_extra_.empty() &&
               !LampSelected() && CanEdit() && !mesh_busy_;
    }
    /** @brief Show physics controls ahead of the other object settings. */
    bool physics_pinned_ = false;
    Simulation simulation_;
    Lighting lighting_;
    int active_light_ = -1;

    /**
     * @brief Preserve the two workspaces' independent overlay preferences.
     */
    bool object_guides_ = true;
    bool render_guides_ = true;

    /**
     * @brief Determine whether the active workspace has a light inspector.
     * @return True for object and render workspaces outside repair.
     */
    [[nodiscard]] bool LightWorkspace() const noexcept {
        return ObjectViewport();
    }

    /**
     * @brief Guard light edits against pending document replacement and modal previews.
     * @return Whether the current document admits a lighting transaction.
     */
    [[nodiscard]] bool LightsReady() const noexcept {
        return ViewportReady();
    }

    /**
     * @brief Decide if editor symbols should be drawn, independently of physical visibility.
     * @return True when the current mode has its overlay enabled.
     */
    [[nodiscard]] bool ShowLightGuides() const noexcept {
        return LightWorkspace() && (mode_ == Mode::RENDER ? render_guides_ : object_guides_);
    }

    /** @brief Validate the transient scene row before accessing the light list. */
    [[nodiscard]] bool LampSelected() const noexcept {
        return selected_objects_.empty() && active_light_ >= 0 &&
               active_light_ < static_cast<int>(lighting_.lamps_.size());
    }
    /**
     * @brief Path samples per pixel.
     */
    int samples_ = 64;
    /** @brief Limit interactive work without lowering the sample count for final images. */
    int preview_samples_ = 16;
    /**
     * @brief Maximum bounce count.
     */
    int bounces_ = 8;
    /**
     * @brief Apply noise reduction.
     */
    bool denoise_ = true;
    /**
     * @brief Image output size index.
     */
    int resolution_ = 0;
    /**
     * @brief Current viewfinder and final image method.
     */
    RenderTier tier_ = RenderTier::NORMAL;
    RasterSettings raster_;
    /**
     * @brief Disable only progressive viewport work while keeping full-quality trace export.
     */
    bool trace_preview_ = true;

    /** @brief Keep the trace session independent of the active tool and inspector. */
    [[nodiscard]] bool TraceSurface() const noexcept {
        return mode_ == Mode::RENDER && tier_ == RenderTier::TRACE && !finish_split_ &&
               ViewportReady() && CanExport();
    }
    /**
     * @brief Selected viewport tool.
     */
    ViewportTool tool_ = ViewportTool::SELECT;
    /** @brief Quantize displacement during interactive object translation only. */
    bool snap_mm_ = false;
    /**
     * @brief Suppress history records for commands that leave the document unchanged.
     * @param other Previous normalized state.
     * @return Whether document settings and scene membership match.
     */
    bool operator==(const State& other) const = default;

    /**
     * @brief Limit the hand gesture to workspaces showing the standard tool rail.
     * @return True when the primary button should pan the viewport.
     */
    [[nodiscard]] bool HandActive() const noexcept {
        return (ObjectViewport() || (mode_ == Mode::EDIT && page_ == Page::OBJECT)) &&
               tool_ == ViewportTool::HAND;
    }
};

}

#endif
