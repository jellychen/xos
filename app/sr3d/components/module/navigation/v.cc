/**
 * @file v.cc
 * @brief Present the bottom viewport controls for free-camera workflows.
 */

#include "v.h"
#include "components/ui/view/base/element-group.h"
#include "../layout/v.h"
#include "../button/v.h"

#include <algorithm>

namespace XOS::Sr3d::Detail {
namespace {

/**
 * @brief Share the dock's pointer feedback while preserving the keyboard focus ring.
 * @param button Configured action or toggle.
 * @param active Whether this item should retain its blue selection surface.
 * @return Compact control with a single focus treatment.
 */
Node DockButton(Node button, bool active = false) {
    return button.Attr("borderless", !active)
        .Attr("hover-border-color", "transparent")
        .Attr("pressed-border-color", "transparent")
        .Attr("hover-background", active ? kBlueHover : Tone("#39393e", "#dde2e9"))
        .Attr("pressed-background", active ? kBluePressed : "transparent")
        .Attr("focus-background", active ? kBlue : "transparent")
        .Attr("focus-ring-color", Tone("#b3ffffff", "#1964c6"));
}

/**
 * @brief Keep the workspace-specific display switch beside the projection controls.
 * @param state Current tool and overlay visibility.
 * @param send Window-local command dispatcher.
 * @return Toggle for rendering guides, topology cage or wireframe.
 */
Node OverlayToggle(const State& state, const Dispatch& send) {
    if (state.object_remesh_ && state.preview_) {
        return DockButton(
            Glyph("grid3x3", "@wire", Bind(send, Command::REMESH_WIRE), state.remesh_wire_),
            state.remesh_wire_);
    }
    if (state.mode_ == Mode::RENDER) {
        if (state.TraceSurface()) {
            return DockButton(
                Glyph("eye", "@liveTrace", Bind(send,Command::TRACE_VIEWPORT), state.trace_preview_),
                state.trace_preview_).Id("tip-@liveTrace");
        }
        const bool visible = state.render_guides_;
        return DockButton(
                   Glyph("grid3x3", "@renderGuides", Bind(send, Command::LIGHT_GUIDES), visible),
                   visible)
            .Id("render-guides")
            .Enabled(state.ViewportReady());
    }
    if (state.SurfaceEditing()) {
        const bool wire = state.surface_.wire_;
        return DockButton(Glyph("wire", "@line", Bind(send, Command::SURFACE_WIRE), wire), wire);
    }
    const bool edit    = state.mode_ == Mode::EDIT;
    const bool visible = edit ? state.show_cage_ : state.outline_;
    const auto toggle  = Bind(send, edit ? Command::MESH_CAGE : Command::OUTLINE);
    return DockButton(Glyph("wire", edit ? "@cage" : "@wire", toggle, visible), visible);
}

/** @brief Only these two buttons follow an automatic axis projection change. */
Node ProjectionButtons(bool perspective, const Dispatch& send) {
    return Row(4).Children(
        DockButton(
            Button(
                "@perspective",
                Bind(send, Command::PROJECTION, 1),
                "cube",
                perspective ? kBlue : kPanel),
            perspective),
        DockButton(
            Button(
                "@parallel",
                Bind(send, Command::PROJECTION, 0),
                "box",
                perspective ? kPanel : kBlue),
            !perspective));
}
}

/** @brief Keep the canvas input owner mounted throughout an orbit. */
void RefreshProjectionButtons(UI::ElementGroup& root, bool perspective, const Dispatch& send) {
    auto slot = std::dynamic_pointer_cast<UI::ElementGroup>(root.FindViewById("projection-slot"));
    if (!slot) return;
    std::string error;
    auto next = UI::BuildLayout(ProjectionButtons(perspective, send), {}, error);
    if (!next) return;
    if (!slot->GetChildren().empty()) {
        static_cast<void>(slot->RemoveChild(*slot->GetChildren().front()));
    }
    slot->AddChild(std::move(next));
}

/**
 * @brief Keep camera access in the same slot across editing and preview modes.
 * @param state Read-only presentation snapshot.
 * @param send Event sink copied into the declaration.
 * @return A detached declaration owned by the caller.
 */
Node Navigation(const State& state, const Dispatch& send) {
    /*
     * Print previews only expose the precision camera action.
     */
    auto       bar   = Row(4).Radius(9).Background(Tone("#202124", "#fcfcfd")).Padding(4);
    const auto orbit = Bind(send, Command::ORBIT);
    if (state.page_ == Page::PRINT) {
        return bar.Children(Button("@orbit", orbit, "orbit").Id("orbit-trigger"));
    }
    bar.Children(
        Row(0).Id("projection-slot").Children(ProjectionButtons(state.perspective_, send)),
        Build::If(!state.RepairActive(), [&] { return OverlayToggle(state, send); }),
        DockButton(Glyph("orbit", "@orbit", orbit)).Id("orbit-trigger"));
    const bool editing = state.mode_ == Mode::EDIT;
    if (state.ObjectViewport() || (editing && state.page_ == Page::OBJECT)) {
        /*
         * Leave both targets in place on deselection. Framing never changes visibility
         * or the current selection, so visible locked objects still count for Frame All.
         */
        const bool ready = !state.mesh_busy_ && !state.importing_ && !state.project_busy_;
        const bool lamp =
            state.LampSelected() && !state.lighting_.lamps_[state.active_light_].hidden_;
        const bool selected =
            ready && (state.SurfaceEditing() ? state.surface_.Selected() : editing ? !state.parts_.empty()
                              : lamp || std::ranges::any_of(state.selected_objects_, [&](int i) {
                                    return state.Visible(i);
                                }));
        const bool visible = (selected && !lamp) || (ready && state.HasVisibleObjects());
        bar.Children(
            HeaderDivider().Height(14),
            DockButton(Glyph("focus", "@frameSelection", Bind(send, Command::VIEW_FRAME, 0)))
                .Id("frame-selection")
                .Enabled(selected),
            Build::If(!state.RepairActive(), [&] {
                return DockButton(Glyph("frame-all", "@frameAll", Bind(send, Command::VIEW_FRAME, 1)))
                    .Id("frame-all")
                    .Enabled(visible);
            }));
    }
    return bar;
}

}
