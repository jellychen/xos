/**
 * @file v.cc
 * @brief Update native layout layers independently.
 */

#include "v.h"
#include "../../module/base/viewport-actions.h"
#include "app/sr3d/event/camera.h"
#include <format>
#include "../../module/surface/palette.h"
#include "../../module/surface/navigation.h"
#include "../../module/transform-field/v.h"
#include "app/sr3d/event/frame-view.h"
#include "app/sr3d/event/cut-feedback.h"
#include "../../module/assistant/v.h"
#include "../../module/rig-editor/v.h"
#include "../../module/base/toolbar-menu.h"
#include "../../module/text-properties/v.h"
#include "../../module/mesh-readout/v.h"
#include "../../module/inspection-navigator/v.h"
#include "../../module/repair-scope/v.h"
#include "../../module/diagnostics/v.h"
#include "../../module/inspector-reveal/v.h"
#include "app/sr3d/event/inspection-focus.h"
#include "app/sr3d/event/tabs.h"
#include "app/sr3d/event/read-cage.h"
#include "app/sr3d/event/sculpt.h"
#include "../../module/brush-rail/m.h"
#include "../../module/brush-value/v.h"
#include "../../module/status-bar/v.h"
#include "../../module/light-slider/v.h"
#include "../../module/camera-settings/v.h"
#include "../../module/panorama-cell/v.h"
#include "../../module/reference-image/v.h"
#include "../../module/surface-shading/v.h"
#include "../../module/primitive/v.h"
#include "../../module/transform/v.h"
#include "app/sr3d/event/action.h"
#include "components/ui/view/controller/container/scroll-view.h"
#include <limits>
#include "../../module/workspace/v.h"
#include "../../module/physics-settings/v.h"
#include "../../module/scene-tree/v.h"
#include "../../module/motion/v.h"
#include "../../module/navigation/v.h"
#include "../../module/render-slots/v.h"
#include "app/sr3d/event/navigation.h"
#include "app/sr3d/event/lens-aspect.h"
#include "../../module/inspection-scan/v.h"
#include "../../module/menu-layer/v.h"

#include <iostream>
#include <iomanip>
#include <sstream>

namespace XOS::Sr3d::Detail {
namespace {

/**
 * @brief Fit the selected trace output inside the free viewport without stretching the lens.
 * @param canvas Available scene area in logical points.
 * @param state Render tier and output size for this window.
 * @return A common camera, overlay and pointer rectangle for the selected composition.
 */
SkRect OutputCanvas(const SkRect& canvas, const State& state) {
    if (state.mode_ != Mode::RENDER ||
        !state.resolution_ || canvas.isEmpty()) {
        return canvas;
    }
    const float scale = std::min(canvas.width() / 16.f, canvas.height() / 9.f);
    return SkRect::MakeXYWH(
        canvas.centerX() - 8.f * scale, canvas.centerY() - 4.5f * scale, 16.f * scale, 9.f * scale);
}

}

/**
 * @brief Create a detached root.
 * @param state Initial presentation.
 * @param events Window-local event channel.
 * @param window Native source of caption geometry.
 */
AioView::AioView(
    const State&                         state,
    const std::shared_ptr<WindowEvents>& events,
    const std::shared_ptr<UI::Window>&   window)
    : state_(state),
      window_(window),
      send_(ActionPublisher(events)),
      surface_(std::make_shared<UI::ElementGroup>()),
      wheel_(*surface_, send_),
      events_(events) {
    SetSize("100%", "100%");
    SetBackground(CurrentPalette().frame_);
    SetClipToOutline(true);
    surface_->SetSize("100%", "100%");
    scene_tree_ = std::make_shared<SceneTreeView>(events_);
    orbit_     = std::make_unique<OrbitController>(events_, *surface_);
    dashboard_ = std::make_shared<DashboardView>(events_, !state.objects_.empty());
    surface_->AddChild(dashboard_);
    timeline_ = std::make_shared<Timeline>(
        events_, [send = send_] { send(Command::PHYSICS_PIN, 0); });
    timeline_->Synchronize(state_);
    surface_->AddChild(timeline_);
    scene_tree_->Synchronize(state_);
    gizmo_ = std::make_shared<ViewGizmo>(events_);
    surface_->AddChild(gizmo_);
    divider_ = std::make_shared<WorkspaceDivider>(events_);
    surface_->AddChild(divider_);
    scene_divider_ = std::make_shared<WorkspaceDivider>(events_, PaneAxis::SCENE_HEIGHT);
    surface_->AddChild(scene_divider_);
    adjust_ = std::make_shared<BrushAdjust>(events_);
    surface_->AddChild(adjust_);
    shelf_ = std::make_shared<BrushShelf>(Publisher());
    surface_->AddChild(shelf_);
    assistant_ = std::make_shared<AssistantView>(events_);
    surface_->AddChild(assistant_);
    assistant_binding_ = events_->Subscribe<AssistantChanged>([this](const auto&) {
        OnLayout();
        events_->Publish(DocumentChanged{});
    });
    AddChild(surface_);
    cut_binding_ = events_->Subscribe<CutFeedback>([this](const CutFeedback& feedback) {
        visible_cuts_ = feedback.count_;
        ShowCutHint();
    });
    history_binding_ = events_->Subscribe<HistoryStatus>([this](const HistoryStatus& status) {
        history_status_ = status;
        ShowHistory();
    });
    trace_stage_binding_ = events_->Subscribe<TraceStage>([this](TraceStage stage) {
        trace_stage_ = stage;
        ShowTraceAction(*surface_,stage);
    });
    preferred_perspective_ = state.ViewPerspective();
    projection_binding_ = events_->Subscribe<CameraChanged>([this](const CameraChanged& camera) {
        if (standard_view_ == camera.StandardView()) {
            return;
        }
        standard_view_ = camera.StandardView();
        const bool perspective = preferred_perspective_ && !(standard_view_ && state_.MeshEditing());
        if (state_.perspective_ != perspective) {
            state_.perspective_ = perspective;
            // Never replace canvas-input while the platform owns mouse capture.
            RefreshProjectionButtons(*surface_, perspective, send_);
        }
    });
    NotifyNavigation(false);
}

/**
 * @brief Describe only actions valid for the strip under the pointer.
 */
void AioView::ShowCutHint() {
    if (state_.handle_tool_ != MeshHandle::LOOP_CUT) {
        return;
    }
    if (const auto guide = surface_->FindViewById("edit-gesture")) {
        guide->SetTextContent(Translate(visible_cuts_ == 0 ? "@cutAim"
                                        : visible_cuts_ == 1 ? "@cutGuide"
                                                             : "@cutEqual"));
    }
    if (const auto amount = surface_->FindViewById("edit-amount")) {
        amount->SetTextContent(visible_cuts_ ? std::to_string(visible_cuts_) + " ×" : "");
    }
}

/**
 * @brief Reflect the latest drag without rebuilding tool controls.
 * @param amount Local millimeters.
 * @param segments Current number of profile strips.
 * @param can_apply A released bevel preview is ready for confirmation.
 */
void AioView::HandleValue(float amount, int segments, bool can_apply) {
    profile_width_ = can_apply ? std::optional(amount) : std::nullopt;
    profile_count_ = segments;
    if (state_.handle_tool_ == MeshHandle::LOOP_CUT) {
        state_.bevel_segments_ = segments;
    }
    if (const auto label = surface_->FindViewById("handle-value")) {
        auto text = std::format("{:.3f} mm", amount);
        label->SetTextContent(text);
        if (state_.ProfileActive()) {
            text += " · " + std::to_string(segments) + " ×";
            if (const auto guide = surface_->FindViewById("edit-gesture")) {
                guide->SetTextContent(Translate(can_apply ? "@profileHint" : "@bevelGuide"));
            }
        }
        if (const auto value = surface_->FindViewById("edit-amount")) {
            value->SetTextContent(text);
        }
    }
    if (const auto count = surface_->FindViewById("profile-count")) {
        count->SetTextContent(std::to_string(segments));
        if (const auto less = surface_->FindViewById("profile-fewer")) {
            less->SetEnabled(segments > 1);
        }
        if (const auto more = surface_->FindViewById("profile-more")) {
            more->SetEnabled(segments < 16);
        }
        if (const auto apply = surface_->FindViewById("profile-apply")) {
            apply->SetEnabled(can_apply);
        }
    }
}

/**
 * @brief Focus the explicit decision when another action would abandon the profile.
 */
void AioView::PromptProfile() {
    if (const auto apply = surface_->FindViewById("profile-apply")) {
        static_cast<void>(apply->RequestFocus());
    }
}

/**
 * @brief Keep disabled actions out of focus and pointer dispatch.
 */
void AioView::ShowHistory() {
    const bool available = !state_.RepairActive() || (!state_.auditing_ && !state_.preview_);
    const auto& draft = state_.surface_;
    const bool stroke = state_.SurfaceEditing() && draft.PointStroke();
    const auto name = [stroke](Key title, Key action) {
        auto result = Translate(title);
        if (!stroke && !action.empty()) {
            result += " · " + Translate(action);
        }
        return result;
    };
    if (const auto undo = surface_->FindViewById("history-undo")) {
        undo->SetAttribute("accessibility-label", name("@undo", history_status_.undo_action_));
        undo->SetEnabled(available && (stroke ? !draft.accept_ && draft.spline_.cursor_ > 0
                                              : history_status_.undo_));
    }
    if (const auto redo = surface_->FindViewById("history-redo")) {
        redo->SetAttribute("accessibility-label", name("@redo", history_status_.redo_action_));
        redo->SetEnabled(available && (stroke ? !draft.accept_ && draft.spline_.cursor_ < draft.spline_.changes_.size()
                                              : history_status_.redo_));
    }
}

/**
 * @brief Send only the workspace constraints needed by navigation subscribers.
 * @param resetHistory Whether the editable geometry changed.
 */
void AioView::NotifyNavigation(bool resetHistory) const {
    events_->Publish(NavigationChanged{
        CanOrbit(state_.page_) && state_.menu_ == Menu::NONE,
        state_.animate_,
        resetHistory,
        state_.HandActive(),
        ActionsForViewport(state_),
        state_.SurfaceEditing() ? SurfaceContext(state_.surface_) : std::nullopt, state_.MeshEditing()});
}

/**
 * @brief Read the document-local visibility for the window's tab strip.
 * @return True while the chat or its compact launcher is visible.
 */
bool AioView::AssistantOpen() const noexcept {
    return assistant_->Open();
}

/**
 * @brief Fit the workspace to the native client rectangle.
 */
void AioView::OnLayout() {
    /*
     * Hidden windows have no client size. Avoid dividing by zero until the first frame.
     */
    const auto bounds = GetBounds();
    if (bounds.isEmpty()) {
        return;
    }
    /*
     * Keep the OS point grid at every size. Only the viewport and scroll ranges
     * stretch. A hidden AppKit caption contributes no leading spacer.
     */
    const auto  window = window_.lock();
    const float inset  = window ? window->GetTitleBarButtonsBounds().right() : 0;
    const auto  size   = SkSize::Make(bounds.width(), bounds.height());
    auto panes = divider_->Arrange(size, assistant_->Reserved(size.width()),
                              state_.SurfaceEditing() && !state_.surface_.view_.inspector_);
    panes.canvas_ = OutputCanvas(timeline_->Arrange(panes.canvas_, state_), state_);
    assistant_->Arrange(size, panes.canvas_, state_);
    // Folding and splitter drags move only the bottom anchors. Keep focused inspector
    // fields, scroll positions and all other controls mounted throughout the transition.
    if (!state_.SurfaceEditing() && chrome_ && size == size_ && inset == state_.caption_inset_ &&
        panes.inspector_ == panes_.inspector_ && panes.canvas_ != panes_.canvas_ &&
        panes.canvas_.left() == panes_.canvas_.left() && panes.canvas_.top() == panes_.canvas_.top() &&
        panes.canvas_.width() == panes_.canvas_.width() && !state_.finish_split_ &&
        !state_.object_remesh_) {
        const auto canvas = panes.canvas_;
        panes_ = panes;
        Compose(false, true);
        if (state_.mode_ == Mode::RENDER && !canvas.isEmpty()) {
            events_->Publish(LensAspect{canvas.width() / canvas.height()});
        }
        const auto anchor = [&](Key id, float value, bool height = false) {
            if (auto slot = surface_->FindViewById(id)) {
                slot->EditLayout([&](YGNodeRef node) {
                    if (height) YGNodeStyleSetHeight(node, value);
                    else YGNodeStyleSetPosition(node, YGEdgeTop, value);
                });
            }
        };
        const float bar = canvas.bottom() - kCanvasInset - kToolbarHeight;
        const bool lift = state_.compact_ || canvas.width() < 400 + 2*(248+kCanvasInset+8);
        anchor("canvas-input", canvas.height(), true);
        if (state_.mode_ == Mode::SCULPT) {
            anchor("tool-strip", canvas.height() - 2 * kCanvasInset, true);
        }
        anchor("projection-bar", bar);
        anchor("canvas-repair-anchor", bar-canvas.top());
        anchor("canvas-mesh-readout", bar+kToolbarHeight/2-10-(lift ? 40 : 0));
        return;
    }
    if (size != size_ || inset != state_.caption_inset_ || panes.canvas_ != panes_.canvas_) {
        const bool firstSurface = size_.isEmpty() && state_.HasSurface();
        panes_                = panes;
        size_                 = size;
        state_.caption_inset_ = inset;
        Compose(false);
        if (firstSurface) events_->Publish(FrameView{false, true});
    }
}

/**
 * @brief Rebuild the renderer only for a changed projection, diagnostic or visibility.
 * @param state Model snapshot after handling an event.
 */
void AioView::Update(const State& state, bool liveText) {
    /*
     * Menu-only transitions leave both the scene and scroll positions alone.
     */
    const bool heldPreview =
        (surface_panel_->dragging_ || dashboard_->SurfaceContact() || state.surface_.dragging_) &&
        state.SurfaceEditing() && state_.SurfaceEditing() && state.active_ == state_.active_ &&
        state.objects_[state.active_].version_ == state_.objects_[state_.active_].version_ &&
        SurfacePreviewArrived(state_.surface_, state.surface_);
    liveText |= heldPreview;
    const auto  before = std::move(state_);
    const float inset  = before.caption_inset_;
    state_                 = state;
    preferred_perspective_ = state.ViewPerspective();
    state_.perspective_    = preferred_perspective_ && !(standard_view_ && state_.MeshEditing());
    /*
     * A preview worker owns the model lock. Browsing the chrome must retain
     * the dashboard's original interactive snapshot and the preview overlay.
     */
    if (profile_width_ && state_.ProfileActive() && state_.mesh_busy_) {
        state_.mesh_busy_ = false;
    } else {
        profile_width_.reset();
    }
    if (state_.mode_ != Mode::SCULPT) {
        smooth_held_ = false;
    }
    if (before.filename_ != state.filename_ || before.project_name_ != state.project_name_ ||
        before.project_dirty_ != state.project_dirty_ ||
        before.SampleRoot() != state.SampleRoot()) {
        events_->Publish(DocumentChanged{});
    }
    const bool textSelection = state_.Single() && state_.mode_ == Mode::OBJECT &&
                               state_.objects_[state_.active_].version_ &&
                               state_.objects_[state_.active_].version_->text_ &&
                               (!before.Single() || before.active_ != state_.active_ ||
                                before.objects_.size() != state_.objects_.size());
    // A quality change can leave the lamp editor mounted at the same scroll offset.
    const bool enginePanel = before.tier_ != state_.tier_ && state_.tab_ == 2;
    const bool selectionBoundary =
        state_.mode_ == Mode::OBJECT &&
        before.selected_objects_.empty() != state_.selected_objects_.empty();
    const bool motion = selectionBoundary || textSelection ||
                        before.RepairActive() != state_.RepairActive() ||
                        bool(before.rig_) != bool(state_.rig_) ||
                        (before.rig_ && state_.rig_ && before.rig_->stage_ != state_.rig_->stage_) ||
                        before.active_light_ != state_.active_light_ ||
                        before.mode_ != state_.mode_ || enginePanel ||
                        before.PaintBrush() != state_.PaintBrush() ||
                        (before.brush_ == 37) != (state_.brush_ == 37) ||
                        (before.brush_ == 38) != (state_.brush_ == 38) ||
                        before.page_ != state_.page_ || before.tab_ != state_.tab_;
    state_.caption_inset_ = inset;
    timeline_->Synchronize(state_);
    if (!size_.isEmpty()) {
        panes_ = divider_->Arrange(size_, assistant_->Reserved(size_.width()),
                              state_.SurfaceEditing() && !state_.surface_.view_.inspector_);
        panes_.canvas_ = OutputCanvas(timeline_->Arrange(panes_.canvas_, state_), state_);
    }
    scene_tree_->Synchronize(state_, false, &before);
    // Republishing navigation finishes the camera gesture and loses the pending click.
    if (!heldPreview) {
        NotifyNavigation(before.repaired_ != state_.repaired_);
    }
    if (!size_.isEmpty()) {
        if (state_.page_ == Page::SCAN && state_.menu_ == Menu::NONE) {
            scan_start_ = std::chrono::steady_clock::now();
        }
        Compose(motion, liveText);
        if (!state_.Findings().empty() && before.finding_row_ != state_.finding_row_) {
            StepFinding(state_);
        } else if (before.finding_row_ >= 0 && state_.finding_row_ < 0) {
            const bool sameTarget = before.report_ == state_.report_ || state_.repair_applied_;
            events_->Publish(InspectionFocus{-1, {}, sameTarget && state_.ObjectReady()});
        }
        if (!state_.RepairActive() && state_.mode_ == Mode::OBJECT &&
            state_.page_ == Page::OBJECT &&
            ((state_.auditing_ && !before.auditing_) ||
             (state_.report_ && (state_.report_ != before.report_ || before.auditing_ ||
                                 state_.cap_open_ != before.cap_open_)))) {
            RevealInspection(*surface_, state_.animate_);
        }
        if (before.MeshEditing() && state_.MeshEditing() && before.active_ == state_.active_ &&
            before.selection_ < state_.selection_ && !before.parts_.empty() &&
            state_.parts_.empty() && state_.handle_tool_ == MeshHandle::NONE) {
            if (const auto hint = surface_->FindViewById("domain-hint")) {
                hint->SetTextContent(Translate(state_.selection_ == 2 ? "@editNoFace" : "@editNoEdge"));
            }
            if (const auto key = surface_->FindViewById("domain-shift")) {
                key->SetVisible(false);
            }
        }
        if (liveText) {
            if (state_.rig_) {
                UpdateRigTimeline(*surface_, *state_.rig_);
                return;
            }
            if (state_.SurfaceEditing()) {
                if (state_.surface_.op_.rebuild_) {
                    const auto& draft = state_.surface_;
                    const auto* report = draft.candidate_ ? RebuildPreview(*draft.candidate_->surface_) : nullptr;
                    if (auto field = surface_->FindViewById("cad-fit-error"))
                        field->SetTextContent(report ? RebuildErrorText(report->deviation_) : "—");
                    if (auto count = surface_->FindViewById("cad-distance"))
                        count->SetTextContent(report ? std::format("{} {}", report->points_, Translate("@cadControlPoint")) : "");
                    if (auto apply = surface_->FindViewById("surface-apply"))
                        apply->SetEnabled(!draft.accept_ && !draft.rejected_ && (draft.running_ || report));
                    return;
                }
                if (const auto& spec = state_.surface_.op_.bridge_) {
                    if (state_.surface_.dragging_) {
                        auto sync = [&](const char* id, double amount) {
                            auto field = surface_->FindViewById(id);
                            if (auto value = dynamic_cast<TransformField*>(field.get())) {
                                value->Present(float(amount), true, false);
                            }
                        };
                        sync("cad-param-a", spec->ends_[0].parameter_);
                        sync("cad-param-b", spec->ends_[1].parameter_);
                        sync("cad-tension-a", spec->ends_[0].tension_);
                        sync("cad-tension-b", spec->ends_[1].tension_);
                    }
                    return;
                }
                const auto& placement = state_.surface_.motion_;
                if (state_.surface_.dragging_ && state_.surface_.drag_limit_ &&
                    state_.surface_.drag_limit_->parameter_ != SurfaceDrag::Parameter::DISTANCE) {
                    const auto& limit = *state_.surface_.drag_limit_;
                    const bool wall = limit.parameter_ == SurfaceDrag::Parameter::WALL;
                    const auto& op = state_.surface_.op_;
                    auto field = surface_->FindViewById(wall ? "cad-extrude-wall" : "cad-extrude-draft");
                    if (auto input = dynamic_cast<TransformField*>(field.get()))
                        input->PresentScrub(float(wall ? op.extrude_wall_ : op.extrude_draft_), limit.bound_);
                    return;
                }
                const auto&  operation = state_.surface_.op_;
                const bool   second = !placement && state_.surface_.second_ && operation.Paired();
                const double amount =
                    placement ? placement->value_ : SurfaceReadout(operation, second);
                const auto   unit   = second
                                          ? (operation.tool_ == SurfaceTool::ANGLED ? "°"
                                             : operation.Array()                    ? ""
                                                                                    : "mm")
                                          : SurfaceUnit(placement ? placement->kind_ : operation.tool_);
                const auto setbackField = surface_->FindViewById("cad-setback");
                const bool distanceEdit = setbackField && operation.tool_ == SurfaceTool::ASYMMETRIC;
                // Keep the captured panel mounted. Its angle row is not a millimeter field.
                const bool crossed = setbackField && operation.tool_ == SurfaceTool::CONIC;
                if (IsBlend(operation.tool_) && !placement) {
                    if (auto title = surface_->FindViewById("cad-command-title")) {
                        const auto tool = operation.tool_ == SurfaceTool::ROUND && operation.amount_ < 0.
                                            ? SurfaceTool::CHAMFER : operation.tool_;
                        title->SetTextContent(Translate(SurfaceLabels::titles[int(tool)]));
                    }
                    if (auto row = surface_->FindViewById("cad-angle-row"))
                        row->SetVisible(!crossed);
                }
                if (state_.surface_.dragging_) {
                    auto field = surface_->FindViewById(
                        placement ? "cad-tool-amount"
                        : second && distanceEdit ? "cad-setback"
                        : second  ? "surface-second"
                                  : "surface-value");
                    if (auto value = dynamic_cast<TransformField*>(field.get())) {
                        const auto& limit = state_.surface_.drag_limit_;
                        const int   sign =
                            !placement && (ChamferDistance(operation.tool_, second) ||
                                           (second && operation.TwoSided())) ? -1 : 1;
                        value->PresentScrub(float(amount), limit ? sign * limit->bound_ : 0);
                    }
                }
                const auto& model = *state_.objects_[state_.active_].version_->surface_;
                // Retain pointer capture while the panel still has its pre-drag layout.
                if (distanceEdit) {
                    auto field = surface_->FindViewById("surface-second");
                    if (auto angle = dynamic_cast<TransformField*>(field.get())) {
                        const auto degrees = ChamferParameter(model, operation, SurfaceTool::ANGLED);
                        angle->SetVisible(bool(degrees));
                        if (degrees) angle->Present(float(*degrees), true, false);
                    }
                } else if (auto value = dynamic_cast<TransformField*>(setbackField.get())) {
                    const auto offset = crossed ? std::optional<double>(operation.secondary_)
                                                : LinkedSetback(model, operation);
                    value->SetVisible(bool(offset));
                    if (offset) value->Present(float(*offset), true, false);
                }
                if (operation.TwoSided() && state_.surface_.symmetric_ && state_.surface_.dragging_) {
                    auto field = surface_->FindViewById("surface-second");
                    if (auto paired = dynamic_cast<TransformField*>(field.get()))
                        paired->Present(float(SurfaceReadout(operation, true)), true, true);
                }
                if (!setbackField && state_.surface_.IndependentContacts() && !second && state_.surface_.dragging_) {
                    auto field = surface_->FindViewById("surface-second");
                    if (auto paired = dynamic_cast<TransformField*>(field.get()))
                        paired->Present(float(SurfaceReadout(operation, true)), true, false);
                }
                if (auto field = surface_->FindViewById("cad-linked-distance")) {
                    const auto setback = state_.surface_.IndependentContacts()
                                             ? std::optional<double>(SurfaceReadout(operation, true))
                                             : LinkedSetback(model, operation);
                    field->SetVisible(bool(setback));
                    if (auto linked = dynamic_cast<TransformField*>(field.get());
                        linked && setback) {
                        linked->Present(float(*setback), true, true);
                    }
                }
                if (auto label = surface_->FindViewById("cad-distance")) {
                    label->SetTextContent(std::format("{:.3f} {}", amount, unit));
                }
                if (auto label = surface_->FindViewById("surface-live")) {
                    label->SetTextContent(std::format("{:.3f}", amount));
                }
                if (auto count = surface_->FindViewById("mesh-counts")) {
                    count->SetTextContent(state_.surface_.dragging_
                        ? std::format("{:.3f} {}", amount, unit)
                        : VisibleCounts(state_));
                }
                return;
            }
            dashboard_->RefreshDimensions();
            if (auto label = surface_->FindViewById("mesh-counts")) {
                label->SetTextContent(VisibleCounts(state_));
            }
            return;
        }
        if (!GetWindowAppearance().reduced_motion_) {
            PlayMotion(*surface_, state_, before);
        }
    }
}

/**
 * @brief Advance the retained counter and the projected guide together on this tab.
 * @param state Checked cursor after navigation in the current report.
 */
void AioView::StepFinding(const State& state) {
    const auto sites = state.Findings();
    if (sites.empty() || state_.report_ != state.report_) {
        return;
    }
    state_.finding_index_ = state.finding_index_;
    if (auto count = surface_->FindViewById("finding-count")) {
        count->SetTextContent(FindingCount(state));
    }
    if (auto size = surface_->FindViewById("opening-size")) {
        size->SetTextContent(OpeningLabel(state));
    }
    events_->Publish(InspectionFocus{state.finding_row_, sites[state.finding_index_]});
}

void AioView::RevealVoxelSettings() {
    if (const auto panel =
            std::dynamic_pointer_cast<UI::ScrollView>(surface_->FindViewById("properties"))) {
        // The scroll view clamps this pending offset when the new panels are measured.
        panel->ScrollTo(std::numeric_limits<float>::max());
    }
}

void AioView::HoldSmooth(bool held, const State& state) {
    if (smooth_held_ == held) {
        return;
    }
    smooth_held_ = held;
    RefreshBrush(state);
}

/**
 * @brief Refresh the temporary tool in place without scrolling the library.
 * @param state Selected brush and persistent tool settings of the current document.
 */
void AioView::RefreshBrush(const State& state) {
    if (state.mode_ == Mode::SCULPT) {
        const bool held = smooth_held_;
        if (const auto label = surface_->FindViewById("current-brush-label")) {
            label->SetTextContent(Translate(state.StrokeLabel(held)));
        }
        const auto& smooth    = state.profiles_[0];
        const bool  temporary = held && state.brush_ != 0;
        if (const auto marker = surface_->FindViewById("brush-smooth-preview")) {
            marker->SetOpacity(temporary ? 1.f : 0.f);
        }
        if (const auto active = surface_->FindViewById("brush-active")) {
            active->SetOpacity(temporary ? .25f : 1.f);
        }
        events_->Publish(BrushFeedback{
            held ? 0 : state.brush_,
            temporary ? smooth.pressure_radius_ : state.pressure_radius_,
            temporary ? smooth.invert_ : state.invert_brush_, false,
            temporary ? smooth.falloff_ : state.falloff_});
    }
}

void AioView::BeginAdjust(bool strength, const State& state) {
    if (state.menu_ != Menu::NONE || state.preview_ || state.channel_busy_ || state.remesh_ ||
        state.project_busy_ || !state.CanEdit() ||
        state.objects_[state.active_].generator_ || adjust_->Dragging() ||
        (state.brush_ == 37 && state.mask_shape_ != 0)) {
        return;
    }
    HoldSmooth(false, state);
    adjust_->Begin(panes_.canvas_, state.radius_, state.strength_, strength, state.animate_);
}

/**
 * @brief Recompose an attached document only if its visible colors changed.
 */
void AioView::RefreshAppearance() {
    if (light_ != CurrentPalette().light_ && !size_.isEmpty()) {
        Compose(false);
    }
}

/**
 * @brief Build detached subtrees before replacing mounted layers.
 * @param motion Whether to animate incoming slot content.
 */
void AioView::Compose(bool motion, bool liveText) {
    assistant_->Arrange(size_, panes_.canvas_, state_);
    /*
     * Finishing the previous stroke must not close a new F gesture. Replacing
     * its canvas, in contrast, invalidates the dial's screen-space anchor.
     */
    shelf_->Validate(state_, panes_.canvas_);
    if (adjust_->IsVisible() && state_.SculptSurface() && state_.menu_ == Menu::NONE &&
        adjust_->SameCanvas(panes_.canvas_)) {
        liveText = true;
    } else {
        adjust_->Cancel();
    }
    /*
     * A popup must always be the last hit-testable sibling.
     */
    const float width  = size_.width();
    const float height = size_.height();
    state_.compact_    = panes_.canvas_.width() < 824;
    state_.edit_width_ = ToolbarWidth(width);
    divider_->SetAttribute("accessibility-label", Translate("@resizeSidebar"));
    scene_divider_->SetAttribute("accessibility-label", Translate("@resizeScene"));
    auto install =
        [&](std::shared_ptr<UI::Element>& previous, const Node& node, std::size_t index) {
            std::string error;
            auto        next = UI::BuildLayout(node, {}, error);
            if (!next) {
                std::cerr << "Sr3D layout: " << error << '\n';
                return;
            }
            if (&previous == &chrome_) {
                surface_panel_->dragging_ = false;
                if (state_.SurfaceEditing()) {
                    if (auto tree = std::dynamic_pointer_cast<UI::ElementGroup>(next)) {
                        dashboard_->SurfacePanelBounds(SurfacePanel::Bind(
                            surface_panel_, *tree, size_, panes_.canvas_,
                            state_.surface_.finder_ || state_.surface_.more_, send_,
                            dashboard_->SurfaceGrip(panes_.canvas_),
                            dashboard_->SurfaceHandleBounds(panes_.canvas_)));
                    }
                }
            }
            if (previous) {
                static_cast<void>(surface_->RemoveChild(*previous));
            }
            previous = std::move(next);
            surface_->InsertChild(index, previous);
        };
    if (popup_) {
        static_cast<void>(surface_->RemoveChild(*popup_));
        popup_.reset();
    }
    /*
     * The shell only maps the active workflow to a canvas slot and visual inputs.
     */
    const auto framing = (state_.page_ == Page::INSPECT || state_.page_ == Page::SCAN)
                             ? Framing::INSPECT
                         : state_.page_ == Page::ADVANCED ? Framing::DETAIL
                         : state_.page_ == Page::COMPARE
                             ? (state_.compare_detail_ ? Framing::COMPARE : Framing::OVERVIEW)
                             : Framing::OBJECT;
    gizmo_->Present(panes_.canvas_, CanOrbit(state_.page_));
    const bool freeView = CanOrbit(state_.page_) && state_.menu_ == Menu::NONE;
    wheel_.Present(freeView ? panes_.canvas_ : SkRect::MakeEmpty(), state_.animate_);
    auto rendered = state_.objects_;
    if (state_.rig_ && state_.rig_->preview_) {
        rendered[state_.active_].version_ = state_.rig_->preview_;
    }
    if (state_.ObjectSolo()) {
        for (int i = 0; i < static_cast<int>(rendered.size()); ++i) {
            rendered[i].hidden_ = !state_.Visible(i);
        }
    }
    if (state_.rig_ && state_.rig_->preview_) {
        // The temporary combined surface already contains these rows.
        for (int i : state_.rig_->members_) {
            if (i != state_.active_) rendered[i].hidden_ = true;
        }
    }
    if (state_.preview_ && !state_.preview_original_ && !state_.object_remesh_) {
        rendered[state_.active_].version_ = state_.preview_;
    }
    SurfaceVersion surfaceSource;
    if (state_.SurfaceEditing()) {
        const auto& draft = state_.surface_;
        surfaceSource = draft.moved_ ? draft.moved_ : draft.operands_ ? draft.operands_
                        : state_.objects_[state_.active_].version_;
        surfaceSource = surface_source_.Resolve(surfaceSource, draft.hidden_);
        rendered[state_.active_].version_ = draft.candidate_
            ? surface_preview_.Resolve(draft.candidate_, RemapVisibility(draft.hidden_, draft.OutputOperation()))
            : surfaceSource;
        if (!draft.candidate_) surface_preview_ = {};
    } else {
        surface_source_ = {};
        surface_preview_ = {};
    }
    if (state_.Mirroring() && state_.mirror_view_) {
        rendered[state_.active_].version_ = state_.mirror_view_;
    }
    // The dashboard composites its interactive controls independently of the trace image.
    const bool live = state_.TraceSurface();
    dashboard_->Present(
        panes_.canvas_,
        {framing,
         state_.MeshEditing() ? preferred_perspective_ : state_.perspective_,
         false,
         state_.page_ != Page::SCAN && framing != Framing::OBJECT && state_.outline_,
         (framing == Framing::DETAIL || framing == Framing::COMPARE) && state_.patch_,
         state_.ViewLens()},
        {state_.RepairActive() ? ViewportTool::SELECT : state_.tool_,
         state_.ViewportReady() && !state_.RepairActive() && !state_.eyedropper_ &&
             (state_.mode_ != Mode::RENDER || (state_.render_guides_ && !state_.finish_split_)),
         !state_.selected_objects_.empty(),
         !state_.LampSelected() && !state_.objects_.empty() &&
             state_.objects_[state_.active_].locked_,
         state_.active_,
         std::move(rendered),
         state_.selected_objects_,
         state_.global_axes_,
         state_.MeshEditing(),
         state_.selection_,
         state_.parts_,
         state_.show_cage_,
         state_.MeshEditing() && state_.pick_through_,
         state_.rig_ || state_.RepairActive() || state_.Isolated(),
         (state_.mesh_busy_ && (state_.mode_ != Mode::SCULPT || state_.remesh_ ||
                                state_.project_busy_ || state_.channel_busy_)) ||
             bool(state_.preview_),
         state_.handle_tool_,
         state_.handle_tool_ == MeshHandle::KNIFE
             ? (state_.knife_shape_ == 1 ? state_.knife_segments_ : state_.knife_sides_)
             : state_.bevel_segments_,
         state_.SculptSurface() ? state_.radius_ : 0,
         state_.invert_brush_,
         state_.knife_shape_,
         state_.stabilizer_,
         state_.pressure_radius_,
         state_.symmetry_,
         state_.brush_,
         state_.mode_ == Mode::SCULPT ? state_.matcap_ : -1,
         state_.mask_shape_,
         state_.mask_through_,
         state_.snap_mm_,
         state_.ObjectViewport() && !state_.RepairActive() && !state_.preview_ ? state_.lighting_ : Lighting{},
         state_.LampSelected() ? state_.active_light_ : -1,
         state_.mode_ == Mode::RENDER,
         state_.object_remesh_ && state_.preview_
             ? (state_.remesh_view_ == 1 ? state_.remesh_split_ : 0)
             : state_.finish_split_,
         state_.ShowLightGuides() && !state_.RepairActive() && !state_.eyedropper_,
         state_.mode_ == Mode::RENDER && state_.tier_ != RenderTier::NORMAL,
         state_.mode_ == Mode::RENDER ? state_.raster_ : RasterSettings{},
         live ? TraceViewport{state_.trace_preview_ ? state_.preview_samples_ : 0, state_.bounces_,
                              state_.denoise_, state_.samples_, state_.resolution_ != 0, state_.animate_}
              : TraceViewport{},
         !state_.Findings().empty(),
         state_.scale_linked_,
         state_.patch_ && state_.report_ && state_.preview_ &&
                 state_.report_->candidate_ == state_.preview_
             ? state_.report_
             : nullptr,
         state_.rig_,
         state_.SurfaceEditing() ? std::optional(state_.surface_) : std::nullopt,
         surfaceSource,
         state_.object_remesh_ ? state_.reconstruction_.comparison_ : nullptr,
         state_.remesh_view_,
         state_.remesh_wire_});
    timeline_->RefreshPreview();
    // A previous stroke can finish while the next is already dragging. Do not detach
    // the canvas that owns pointer capture just to rebuild its inspector.
    if (liveText || dashboard_->HasContact()) {
        return;
    }
    const bool appearanceChanged = light_ != CurrentPalette().light_;
    if (appearanceChanged) {
        light_ = CurrentPalette().light_;
        SetBackground(CurrentPalette().frame_);
        dashboard_->RefreshAppearance();
        gizmo_->RefreshAppearance();
        scene_tree_->RefreshAppearance();
        timeline_->Invalidate();
    }
    float anchorLeft = 0;
    if (const auto* id = ToolbarTrigger(state_.menu_)) {
        const auto trigger = surface_->FindViewById(id);
        for (auto* node = trigger.get(); node && node != surface_.get(); node = node->GetParent()) {
            anchorLeft += node->GetBounds().left();
        }
    }
    if (appearanceChanged || state_.menu_ == Menu::NONE || !chrome_ ||
        chrome_->GetBounds().width() != width ||
        chrome_->GetBounds().height() != height) {
        /*
         * ScrollView accepts a pending offset before Yoga computes the new range.
         * A render inspector resumes independently of the list it replaces.
         */
        const auto scroll = [this](Key id) {
            return std::dynamic_pointer_cast<UI::ScrollView>(surface_->FindViewById(id));
        };
        /*
         * A second command can arrive before the first layout has applied
         * the pending offset. Only a measured rail has a meaningful position.
         */
        if (const auto rail = scroll("brushes"); rail && !rail->GetBounds().isEmpty()) {
            brush_offset_ = rail->GetScrollOffset();
        }
        const auto oldBones = scroll("rig-bones");
        const float boneOffset = oldBones ? oldBones->GetScrollOffset() : 0;
        const auto  properties = scroll("properties");
        const float previous   = properties ? properties->GetScrollOffset() : 0;
        float       offset     = motion ? 0 : previous;
        if (state_.mode_ == Mode::RENDER) {
            offset = render_scroll_.Activate(state_, previous);
        } else if (motion) {
            render_scroll_ = {};
        }
        const bool pinned = state_.physics_pinned_ && state_.ObjectViewport() && !state_.RepairActive();
        if (motion) {
            unpinned_offset_ = 0;
        }
        if (pinned != pinned_panel_) {
            if (pinned) {
                unpinned_offset_ = offset;
            }
            offset = pinned ? 0 : unpinned_offset_;
            pinned_panel_ = pinned;
        }
        /*
         * Ask only after Present has installed the current scene. Imported polygons
         * need their original corner count, which cannot be inferred from triangles.
         */
        state_.source_corners_ = 0;
        if (state_.mode_ == Mode::EDIT && state_.CanEdit()) {
            const auto& item = state_.objects_[state_.active_];
            if (!item.version_ && !item.generator_) {
                events_->Publish(ReadCage{state_.active_, [this](const auto& cage) {
                                              state_.source_corners_ =
                                                  cage ? cage->corners_.size() : 0;
                                          }});
            }
        }
        install(chrome_, Workspace(state_, send_, size_, panes_), 1);
#ifdef NXR_HAS_JOLT
        timeline_->ObservePhysics(BindPhysicsControls(*surface_, state_));
        timeline_->ObserveDrop(BindDropChart(*surface_));
        timeline_->ObserveBake(BindBakeProgress(*surface_));
#endif
        if (trace_stage_ != TraceStage::PREVIEW) {
            ShowTraceAction(*surface_,trace_stage_);
        }
        lens_binding_ = {};
        if ((state_.mode_ == Mode::RENDER || state_.SurfaceEditing()) && !panes_.canvas_.isEmpty()) {
            lens_binding_ = BindCameraSettings(
                *surface_, state_, panes_.canvas_.width() / panes_.canvas_.height(), events_);
        }
        if (const auto bones = scroll("rig-bones"); bones && state_.rig_) {
            const float top = state_.rig_->active_ * 28.f;
            bones->ScrollTo(std::clamp(boneOffset, std::max(0.f, top - 112.f), top));
        }
        scene_divider_->SetVisible(!state_.RepairActive() && !state_.rig_);
        scene_divider_->ArrangeScene(
            panes_.inspector_, surface_->FindViewById("scene"), SceneHeight(state_));
        ShowHistory();
        ShowCutHint();
        if (profile_width_) {
            HandleValue(*profile_width_, profile_count_, true);
        }
        transform_binding_ = BindTransform(*surface_, events_);
        light_binding_ = {};
        panorama_binding_ = {};
        if (state_.LightWorkspace() && !state_.preview_) {
            light_binding_ = BindLightSliders(*surface_, state_, events_);
            panorama_binding_ = BindPanorama(*surface_, events_);
            BindReference(*surface_, state_, events_);
            BindShading(*surface_, state_, events_);
        }
        if (state_.mode_ == Mode::SCULPT) {
            brush_binding_ = BindBrushPreview(*surface_, events_);
            brush_hints_   = BindBrushHints(*surface_, events_);
        } else {
            brush_binding_ = {};
            brush_hints_   = {};
        }
        if (auto panel =
                std::dynamic_pointer_cast<UI::ElementGroup>(surface_->FindViewById("type-panel"))) {
            BindTextPanel(*panel, send_);
            ShowTextProfile(*panel, *state_.objects_[state_.active_].version_->text_);
        }
        primitive_binding_ = BindPrimitive(*surface_, state_, events_);
        if (CanOrbit(state_.page_) && chrome_) {
            if (const auto input = surface_->FindViewById("canvas-input")) {
                dashboard_->BindInput(*input, *surface_);
            }
        }
        if (const auto rail = scroll("brushes")) {
            const float heightAvailable = panes_.canvas_.height() - 2 * kCanvasInset - kShelfHeight;
            if (state_.brush_ != revealed_brush_ || rail_height_ > heightAvailable) {
                brush_offset_ =
                    RevealBrush(BrushSlot(state_.brush_), brush_offset_, heightAvailable);
                revealed_brush_ = state_.brush_;
            }
            rail_height_ = heightAvailable;
            rail->ScrollTo(brush_offset_);
        } else {
            revealed_brush_ = -1;
        }
        if (state_.SculptSurface()) {
            RefreshBrush(state_);
        }
        scene_tree_->Mount(*surface_);
        if (const auto panel = scroll("properties")) {
            if (properties && properties != panel && !motion && !appearanceChanged &&
                state_.animate_ && !GetWindowAppearance().reduced_motion_) {
                TransitionBodies(*properties, *panel, GetLayoutScale());
            }
            panel->ScrollTo(offset);
        }

        /*
         * A size-only rebuild keeps the running pass on its original timeline.
         */
        if (state_.page_ == Page::SCAN && state_.menu_ == Menu::NONE && state_.animate_) {
            const auto elapsed = std::chrono::steady_clock::now() - scan_start_;
            AnimateScan(
                *surface_, state_, std::chrono::duration<float, std::milli>(elapsed).count());
        }
    }
    if (state_.menu_ != Menu::NONE) {
        float anchorTop = kTitleHeight;
        if (state_.menu_ == Menu::LAMP_TINT ||
            state_.menu_ == Menu::AMBIENT_TINT || state_.menu_ == Menu::FINISH_LIST ||
            state_.menu_ == Menu::FINISH_MAP || state_.menu_ == Menu::FINISH_TINT) {
            const auto trigger = surface_->FindViewById(
                state_.menu_ == Menu::FINISH_LIST ? "finish-list"
                : state_.menu_ == Menu::FINISH_MAP
                    ? "finish-map-" + std::to_string(state_.map_channel_)
                : state_.menu_ == Menu::FINISH_TINT
                    ? (state_.tint_channel_ == Channel::EMISSION ? "finish-emission" : "finish-color")
                : state_.menu_ == Menu::LAMP_TINT   ? "lamp-color"
                                                    : "ambient-color");
            anchorTop  = 0;
            anchorLeft = panes_.inspector_.left();
            for (auto* node = trigger.get(); node && node != surface_.get(); node = node->GetParent()) {
                anchorTop += node->GetBounds().top();
                if (const auto* scroll = dynamic_cast<const UI::ScrollView*>(node)) {
                    anchorTop -= scroll->GetScrollOffset();
                }
            }
        }
        install(
            popup_,
            MenuLayer(state_, send_, width, height, anchorLeft, anchorTop),
            surface_->GetChildren().size());
    }
}

}
