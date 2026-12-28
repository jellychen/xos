/**
 * @file v.h
 * @brief Retain a GPU surface beneath replaceable Aio slots.
 */

#ifndef APP_SR3D_COMPONENTS_ACT_AIO_V_H
#define APP_SR3D_COMPONENTS_ACT_AIO_V_H

#include "app/sr3d/historical/items/document.h"
#include "../../module/base/state.h"
#include "../../module/surface/panel.h"
#include "../../module/surface/visibility.h"
#include "../../module/render-properties/m.h"
#include "../../module/scene-tree/v.h"
#include "../../module/workspace-divider/v.h"
#include "../../module/dashboard/v.h"
#include "../../module/timeline/v.h"
#include "../../module/brush-adjust/v.h"
#include "../../module/brush-rail/v.h"
#include "../../module/dashboard-view-wheel/v.h"
#include "../../module/orbit/c.h"
#include "../../module/gizmo/v.h"
#include "app/sr3d/event/command.h"
#include "app/sr3d/event/trace-output.h"
#include "components/ui/view/base/element-group.h"

#include <chrono>

namespace XOS::Sr3d::Detail {
class AssistantView;

/**
 * @brief Construct on the UI thread. The controller owns the event route.
 */
class AioView final : public UI::ElementGroup {
public:

    /**
     * @brief Attach document state to the adaptive shell.
     * @param state Initial presentation.
     * @param events Window-local event channel.
     * @param window Native source of the current caption insets.
     */
    AioView(
        const State&                         state,
        const std::shared_ptr<WindowEvents>& events,
        const std::shared_ptr<UI::Window>&   window);
    /**
     * @brief Replace only the layers affected by a command.
     * @param state Updated snapshot.
     */
    void Update(const State& state, bool liveText = false);

    /** @brief A short selection job may finish before its busy state is ever painted. */
    [[nodiscard]] bool ShowingMeshProgress() const noexcept {
        return state_.mesh_busy_ || state_.mesh_error_ || state_.subdivision_failed_;
    }

    /**
     * @brief Resolve a desktop update after attachment or an OS notification.
     */
    void RefreshAppearance();

    /**
     * @brief Reflect only this document's assistant in the shared tab strip.
     * @return Whether its dock, floating panel or launcher is visible.
     */
    [[nodiscard]] bool AssistantOpen() const noexcept;

    /**
     * @brief Refresh the cursor and camera without rebuilding controls during key repeat.
     * @param state Active tab with the same inspection and a new finding index.
     */
    void StepFinding(const State& state);

    /** @brief Reveal the reconstruction panel at the end of the sculpt inspector. */
    void RevealVoxelSettings();

    /** @brief Route document shortcuts to the retained transport. */
    [[nodiscard]] Timeline& Transport() const { return *timeline_; }
    bool ToggleStrokeReference() { return dashboard_->ToggleStrokeReference(); }
    [[nodiscard]] std::optional<glm::dvec3> StrokeCursor(int axis) const { return dashboard_->StrokeCursor(axis); }
    [[nodiscard]] std::optional<PlaneFrame> CameraPlane() const { return dashboard_->CameraPlane(); }
    bool RigKey(const UI::KeyEvent& key) { return dashboard_->RigKey(key); }
    void CancelRigTransform() { dashboard_->CancelRigTransform(); }

    /** @brief Reply to a scene metadata query from the document bus. */
    void PublishScene() {
        scene_tree_->Synchronize(state_, true);
    }

    void Reparent(const std::shared_ptr<UI::Window>& window) {
        window_ = window;
    }

    /** @brief A held shortcut changes presentation without editing document history. */
    void HoldSmooth(bool held, const State& state);

    /**
     * @brief Expose this window's held-key gesture to native input dispatch.
     * @return Overlay scoped to the active workspace.
     */
    [[nodiscard]] BrushAdjust& Adjust() noexcept {
        return *adjust_;
    }

    /**
     * @brief Start an eligible sculpt adjustment without changing the active tool.
     * @param strength Adjust strength on Shift+F.
     * @param state Document snapshot for the original brush.
     */
    void BeginAdjust(bool strength, const State& state);

    [[nodiscard]] BrushShelf& Shelf() noexcept { return *shelf_; }
    void BrowseBrushes(const State& state) {
        if (!adjust_->IsVisible() && !adjust_->Dragging() && state.SculptSurface() &&
            state.menu_ == Menu::NONE && !state.project_busy_ && !state.channel_busy_) {
            HoldSmooth(false, state);
            shelf_->Open(state, panes_.canvas_, adjust_->PointerPosition());
        }
    }

    [[nodiscard]] bool SmoothHeld() const noexcept {
        return smooth_held_;
    }

    /** @brief Update a transient readout without releasing native pointer capture. */
    void HandleValue(float amount, int segments, bool can_apply = false);

    /**
     * @brief Direct attention to a pending bevel without changing the selection.
     */
    void PromptProfile();

    /**
     * @brief Publish a continuation after closing a modal window.
     * @return Window-scoped action publisher.
     */
    [[nodiscard]] const Dispatch& Publisher() const noexcept {
        return send_;
    }

    /**
     * @brief Validate the first frame of the mounted dashboard.
     * @param error Receives a startup diagnostic.
     * @return True once the scene producer is attached.
     */
    [[nodiscard]] bool CheckFrame(std::string& error) {
        return dashboard_->CheckFrame(error);
    }

    /**
     * @brief Route native shortcut and pointer samples into this window's menu.
     * @return The dashboard navigation overlay.
     */
    [[nodiscard]] DashboardViewWheel& ViewWheel() noexcept {
        return wheel_;
    }

private:

    /**
     * @brief Fit the viewport and inspector to the available logical window size.
     */
    void OnLayout() override;
    /**
     * @brief Render the current layers into the client surface.
     * @param motion Whether the workspace context changed.
     */
    void Compose(bool motion, bool liveText = false);
    void RefreshBrush(const State& state);
    /**
     * @brief Publish a snapshot of camera availability and motion preferences.
     * @param resetHistory Whether the editable geometry changed.
     */
    void NotifyNavigation(bool resetHistory) const;

    /**
     * @brief Window-owned orientation overlay with a separate subscription.
     */
    std::shared_ptr<ViewGizmo> gizmo_;
    /**
     * @brief Last installed snapshot.
     */
    State state_;
    /** @brief Standard views override only presentation. The document keeps its projection. */
    bool                     preferred_perspective_ = true;
    bool                     standard_view_ = false;
    Subscriber::Subscription projection_binding_;

    /**
     * @brief Last mounted palette, allowing inactive tabs to update lazily.
     */
    bool light_ = CurrentPalette().light_;
    std::shared_ptr<SceneTreeView> scene_tree_;
    bool  smooth_held_ = false;
    /**
     * @brief Query the actual caption inset after a full-screen transition.
     */
    std::weak_ptr<UI::Window> window_;
    /**
     * @brief Last visible brush offset across toolbar replacement.
     */
    float                        brush_offset_   = 0;
    float                        unpinned_offset_ = 0;
    bool                         pinned_panel_ = false;
    float                        rail_height_    = 0;
    int                          revealed_brush_ = -1;
    std::shared_ptr<BrushAdjust> adjust_;
    std::shared_ptr<BrushShelf> shelf_;
    Subscriber::Subscription     brush_binding_;

    /**
     * @brief Replace the adjustment hints subscription when remounting the footer.
     */
    Subscriber::Subscription     brush_hints_;

    /**
     * @brief Width in millimeters and segment count retained across layout changes.
     */
    std::optional<float> profile_width_;
    int                  profile_count_ = 1;

    /**
     * @brief Number of cuts currently previewed on an eligible edge.
     */
    int                      visible_cuts_ = 0;
    Subscriber::Subscription cut_binding_;

    /**
     * @brief Refresh the retained loop-cut hint after a hit or layout change.
     */
    void ShowCutHint();

    /**
     * @brief Event route borrowed from the session.
     */
    Dispatch send_;
    /**
     * @brief Stable parent of scene, chrome and popup.
     */
    std::shared_ptr<UI::ElementGroup> surface_;
    /**
     * @brief Transient overlay above all mode-specific tools.
     */
    DashboardViewWheel wheel_;
    /**
     * @brief Scope camera events and gesture history to this window.
     */
    std::shared_ptr<WindowEvents>    events_;
    std::unique_ptr<OrbitController> orbit_;
    /**
     * @brief Dashboard retained on ordinary edits.
     */
    std::shared_ptr<DashboardView> dashboard_;
    std::shared_ptr<Timeline> timeline_;

    /**
     * @brief Keep conversation state across mode changes and observe its layout requests.
     */
    std::shared_ptr<AssistantView> assistant_;
    Subscriber::Subscription       assistant_binding_;
    /**
     * @brief Mounted mode-specific components.
     */
    std::shared_ptr<UI::Element> chrome_;
    /** @brief Remember the position of each inspector only in this render session. */
    RenderScroll render_scroll_;
    SurfaceDisplay surface_source_, surface_preview_;
    std::shared_ptr<SurfacePanel> surface_panel_ = std::make_shared<SurfacePanel>();
    /**
     * @brief Passive light readouts for the currently mounted inspector.
     */
    Subscriber::Subscription light_binding_;
    /**
     * @brief Synchronize retained FOV controls while the timeline is resized.
     */
    Subscriber::Subscription lens_binding_;

    /**
     * @brief Tracks the current image well only for the lifetime of this mount.
     */
    Subscriber::Subscription panorama_binding_;
    Subscriber::Subscription transform_binding_;
    /**
     * @brief Retain history availability when the title row is remounted.
     */
    HistoryStatus            history_status_{};
    Subscriber::Subscription history_binding_;
    TraceStage trace_stage_ = TraceStage::PREVIEW;
    Subscriber::Subscription trace_stage_binding_;
    /**
     * @brief Update the buttons without rebuilding the viewport or inspector.
     */
    void                     ShowHistory();
    Subscriber::Subscription primitive_binding_;
    /**
     * @brief Optional transient menu.
     */
    std::shared_ptr<UI::Element> popup_;
    /**
     * @brief Current native client size in logical points.
     */
    SkSize size_ = SkSize::MakeEmpty();
    /**
     * @brief Retain capture while the neighboring slot subtrees are replaced.
     */
    std::shared_ptr<WorkspaceDivider> divider_;
    /** @brief Retained independent drag target below the scene. */
    std::shared_ptr<WorkspaceDivider> scene_divider_;
    /**
     * @brief One resolved layout shared by renderer and controls.
     */
    WorkspaceBounds panes_;
    /**
     * @brief Visual pass origin retained while dragging the divider.
     */
    std::chrono::steady_clock::time_point scan_start_;
};

}

#endif
