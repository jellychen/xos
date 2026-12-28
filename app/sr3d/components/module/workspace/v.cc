/**
 * @file v.cc
 * @brief Mount named contributions without depending on mode-specific widgets.
 */

#include "v.h"
#include "../rig-editor/v.h"
#include "../layout/v.h"
#include "../title-bar/v.h"
#include "../object-slots/v.h"
#include "../edit-slots/v.h"
#include "../surface/v.h"
#include "../sculpt-slots/v.h"
#include "../render-slots/v.h"
#include "../physics-settings/v.h"
#include "../status-bar/v.h"
#include "../tool-rail/v.h"
#include "../scene-tree/v.h"
#include "../navigation/v.h"
#include "../material-split/v.h"
#include "../remesh-overlay/v.h"
#include "../inspector/v.h"
#include "../tool-hint/v.h"
#include "../repair-guide/v.h"
#include "../orbit/v.h"
#include "../mesh-readout/v.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Choose a slot provider for the active mode.
 * @param state Read-only presentation snapshot.
 * @param send Event sink copied into the declaration.
 * @return Detached contributions for the active workbench.
 */
Slots ComposeSlots(const State& state, const Dispatch& send, float width) {
    /*
     * Common defaults can be replaced or removed by each provider.
     */
    Slots slots;
    if (state.rig_) {
        MountRig(slots, state, send);
        return slots;
    }
    if (!state.RepairActive()) {
        slots.scene_ = SceneTree(state, send);
        if (!state.object_remesh_) {
            slots.tools_ = ToolRail(state, send);
        }
    }
    slots.status_ = StatusBar(state);
    if (CanOrbit(state.page_)) {
        slots.navigation_ = Navigation(state, send);
    }
    switch (state.mode_) {
    case Mode::OBJECT: MountObject(slots, state, send); break;
    case Mode::EDIT:
        if (state.SurfaceEditing()) MountSurface(slots, state, send);
        else MountEdit(slots, state, send);
        break;
    case Mode::SCULPT: MountSculpt(slots, state, send); break;
    case Mode::RENDER: MountRender(slots, state, send, width); break;
    }
#ifdef NXR_HAS_JOLT
    if (state.mode_ == Mode::RENDER) {
        if (state.physics_pinned_) {
            auto panels = Build::Column().Gap(kPanelGap);
            AppendPhysicsSettings(panels, state, send);
            slots.properties_ = panels.Children(std::move(slots.properties_));
        } else {
            AppendPhysicsSettings(slots.properties_, state, send);
        }
    }
#endif
    return slots;
}

/**
 * @brief Mount controls on the desktop grid above the retained scene.
 * @param state Read-only presentation snapshot.
 * @param send Event sink copied into the declaration.
 * @param size Full logical client size.
 * @param panes Resolved canvas and inspector rectangles.
 * @return A detached declaration owned by the caller.
 */
Node Workspace(
    const State&           state,
    const Dispatch&        send,
    SkSize                 size,
    const WorkspaceBounds& panes) {
    /*
     * Keep the renderer outside this replaceable tree to preserve GPU resources.
     */
    auto        slots     = ComposeSlots(state, send, size.width());
    const float width     = size.width();
    const float height    = size.height();
    const auto& canvas    = panes.canvas_;
    const auto& inspector = panes.inspector_;
    const float navigationWidth =
        (state.ObjectViewport() || state.mode_ == Mode::EDIT) ? kNavigationWidth : 340.f;
    const bool liftReadout =
        state.compact_ || canvas.width() < navigationWidth + 2 * (248 + kCanvasInset + 8);
    const float center  = canvas.centerX();
    const float left    = canvas.left() + kCanvasInset;
    const float top     = canvas.top();
    const float railTop = top + (state.SurfaceEditing() ? std::max(kCanvasInset,(canvas.height()-446.f)*.5f) : kCanvasInset);
    auto        workspace =
        At(0, 0, width, height)
            .Id("workspace")
            .Children(
                (state.object_remesh_ && state.preview_
                     ? RemeshOverlay(state, canvas)
                     : state.mode_ == Mode::OBJECT && !state.rig_
                     ? RepairGuide(state, send, canvas)
                     : At(canvas.left(), canvas.top(), canvas.width(), canvas.height()))
                    .Id("canvas-input"),
                Build::If(
                    state.CanFinish() && state.finish_split_,
                    [&] { return MaterialSplit(canvas, state.finish_split_, send); }),
                Build::If(state.object_remesh_ && state.preview_ && state.remesh_view_ == 1, [&] {
                    return MaterialSplit(canvas, state.remesh_split_, send, Command::REMESH_SPLIT);
                }),
                TitleBar(state, send, std::move(slots.header_), width),
                Build::If(
                    slots.tools_.has_value(),
                    [&] {
                        /*
                         * Fixed rails own only their visible controls. A full-height hit area
                         * would swallow selection and the inspection shortcut below it.
                         */
                        auto strip = At(left, railTop, 62, canvas.bottom() - kCanvasInset - railTop);
                        if (state.mode_ != Mode::SCULPT) {
                            strip.Width("auto").Height("auto");
                        }
                        return strip.Id("tool-strip")
                            .Attr("align-items", "start")
                            .Children(std::move(*slots.tools_));
                    }),
                Build::If(state.SurfaceEditing() && state.surface_.work_.Locked(), [&] {
                    return At(center-92.f, top+8.f,184.f,34.f)
                        .Id("cad-workplane")
                        .Children(PlaneBadge(state.surface_,send));
                }),
                Build::If(!state.rig_ && state.page_ != Page::COMPARE, [&] {
                    return At(canvas.right() - kCanvasInset - 248,
                              canvas.bottom() - kCanvasInset - kToolbarHeight / 2 - 10 -
                                  (liftReadout ? 40 : 0),
                              248,
                              20)
                        .Id("canvas-mesh-readout")
                        .Children(MeshReadout(state));
                }),
                Build::If(
                    slots.overlay_.has_value(),
                    [&] {
                        if (state.SurfaceEditing()) {
                            if(state.surface_.finder_||state.surface_.more_) {
                                const float width = std::min(state.surface_.more_ ? 224.f : 420.f, std::max(180.f,canvas.width()-80.f));
                                return Build::Column().Id("mode-overlay").Width(width).Height("auto")
                                    .Attr("position","absolute").Attr("bottom",height-canvas.bottom()+kCanvasInset+kToolbarHeight+8)
                                    .Attr("left",center-width*.5f).Children(std::move(*slots.overlay_));
                            }
                            return Build::Column().Id("mode-overlay").Width(260).Height("auto")
                                .Attr("position","absolute").Attr("bottom",height-canvas.bottom()+kCanvasInset+kToolbarHeight+9)
                                .Attr("left",left+52).Children(std::move(*slots.overlay_));
                        }
                        return At(center + (state.compact_ ? 0 : 72), height * .29f, 250, 160)
                            .Id("mode-overlay")
                            .Attr("align-items", "start")
                            .Children(std::move(*slots.overlay_));
                    }),
                Build::If(
                    slots.navigation_.has_value(),
                    [&] {
                        return At(center - navigationWidth / 2,
                                  canvas.bottom() - kCanvasInset - kToolbarHeight,
                                  navigationWidth,
                                  kToolbarHeight)
                            .Id("projection-bar")
                            .Center()
                            .Children(OrbitAnchor(navigationWidth), std::move(*slots.navigation_));
                    }),
                Build::If(!inspector.isEmpty(), [&] {
                    return At(inspector.left(), inspector.top(), inspector.width(), inspector.height())
                        .Id("inspector")
                        .Children(Inspector(slots));
                }),
                At(0, inspector.bottom(), width, kStatusHeight).Children(std::move(slots.status_)),
                Build::If(
                    state.rig_ && state.rig_->Posing() && state.rig_->tracks_,
                    [&] {
                        return At(canvas.left(), canvas.bottom() + kPanelGap, canvas.width(), 34)
                            .Background(kPanel)
                            .Radius(kPanelRadius)
                            .PaddingHorizontal(6)
                            .PaddingVertical(2)
                            .Children(RigTimeline(*state.rig_, send, canvas.width()));
                    }));
    workspace.Children(
        ToolHint::BuildLabel(state.animate_, false), ToolHint::BuildLabel(state.animate_, true));
    return workspace;
}

}
