/**
 * @file viewport-actions.h
 * @brief Resolve viewport operations from the current workspace and document selection.
 */

#ifndef APP_SR3D_COMPONENTS_MODULE_BASE_VIEWPORT_ACTIONS_H
#define APP_SR3D_COMPONENTS_MODULE_BASE_VIEWPORT_ACTIONS_H

#include "state.h"
#include "app/sr3d/event/viewport-actions.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Separate framing a subject from permission to modify its selection.
 * @param state Current document, borrowed for the duration of the query.
 * @return Actions that can be issued from the dashboard without changing workspaces.
 */
[[nodiscard]] inline ViewportActions ActionsForViewport(const State& state) {
    if (state.SurfaceEditing()) {
        return {.selected_ = state.surface_.Selected() || bool(state.surface_.curve_)};
    }
    if (state.MeshEditing()) {
        const bool selected = !state.parts_.empty();
        const bool clear    = selected && !state.mesh_busy_ && !state.project_busy_;
        const bool remove   = clear && !state.Mirroring() && state.CanEdit() &&
                            !state.objects_[state.active_].generator_;
        return {selected, clear, remove, true};
    }

    /*
     * Repair and sculpt reuse a selected scene root as their working surface.
     * Keep framing available while protecting that root from scene commands.
     */
    const bool lamp     = state.LampSelected();
    const bool selected = lamp || !state.selected_objects_.empty() || !state.scene_extra_.empty();
    const bool clear    = selected && state.ViewportReady() && !state.RepairActive();
    const bool remove   = clear && state.scene_extra_.empty() &&
                        (state.CanRemoveSelection() || (lamp && state.LightsReady()));
    return {selected, clear, remove, false};
}

}

#endif
