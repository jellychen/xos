/**
 * @file selection-key.h
 * @brief Resolve selection shortcuts without sending input to an unrelated workspace.
 */

#ifndef APP_SR3D_COMPONENTS_ACT_AIO_SELECTION_KEY_H
#define APP_SR3D_COMPONENTS_ACT_AIO_SELECTION_KEY_H

#include "../../module/base/viewport-actions.h"
#include "app/sr3d/event/command.h"
#include "app/sr3d/model/topology.h"
#include "components/ui/backend/key-event.h"

#include <optional>
#include <utility>

namespace XOS::Sr3d::Detail {

/**
 * @brief Identify Backspace and forward Delete on the native desktop backends.
 * @param symbol Normalized key symbol.
 * @return True for either deletion key, including the XKB keypad variant.
 */
[[nodiscard]] inline bool IsRemovalKey(std::uint32_t symbol) noexcept {
    return symbol == 8 || symbol == 127 || symbol == 0xff08 || symbol == 0xffff ||
           symbol == 0xff9f;
}

/**
 * @brief Route a non-text key press through the same command as the active toolbar.
 * @param state Current tab and selection.
 * @param key Native input after the focused control and any active overlay.
 * @return Command and argument, or no intent for a reserved or unsupported chord.
 */
[[nodiscard]] inline std::optional<std::pair<Command, int>> SelectionKey(
    const State& state,
    const UI::KeyEvent& key) {
    if (!key.pressed_ || key.shift_ || state.menu_ != Menu::NONE || state.rig_ ||
        state.SurfaceEditing() || state.RepairActive() || state.project_busy_ || state.importing_ ||
        state.page_ != Page::OBJECT || state.auditing_ || state.preview_) {
        return {};
    }

    const auto symbol   = key.symbol_;
    const bool modified = key.control_ || key.super_;
    if (!modified && !key.alt_ && (symbol == '/' || symbol == 0xffaf)) {
        if ((state.MeshEditing() || state.SculptSurface()) && !state.mesh_busy_) {
            return std::pair{Command::MESH_ISOLATE, 0};
        }
        if (state.ObjectReady() && (state.ObjectSolo() || state.CanRemoveSelection())) {
            return std::pair{Command::OBJECT_SOLO, 0};
        }
        return {};
    }
    if (state.mesh_busy_ || (!state.MeshEditing() && !state.ViewportReady())) {
        return {};
    }

    /*
     * Do not scan a large object selection on every unrelated keystroke.
     * Only a destructive action needs to validate the entire set.
     */
    if (IsRemovalKey(symbol) && !modified && !key.alt_) {
        const auto actions = ActionsForViewport(state);
        if (!actions.removable_) {
            return {};
        }
        if (actions.parts_) {
            return std::pair{Command::MESH_ACTION, static_cast<int>(MeshAction::REMOVE)};
        }
        return std::pair{Command::DELETE_SELECTED, 0};
    }
    if (state.MeshEditing() && state.Mirroring() && !key.alt_) {
        return {};
    }
    if ((symbol == 'a' || symbol == 'A') && !(modified && key.alt_)) {
        if (key.alt_) {
            return std::pair{state.MeshEditing() ? Command::MESH_CLEAR : Command::DESELECT_ALL, 0};
        }
        if (state.MeshEditing()) {
            return std::pair{Command::MESH_ACTION, static_cast<int>(MeshAction::ALL)};
        }
        return std::pair{Command::OBJECT_ALL, 0};
    }
    if (modified && !key.alt_ && (symbol == 'i' || symbol == 'I')) {
        if (state.MeshEditing()) {
            return std::pair{Command::MESH_ACTION, static_cast<int>(MeshAction::INVERT)};
        }
        return std::pair{Command::OBJECT_INVERT, 0};
    }
    if (state.ViewportReady() && !modified && key.alt_ && (symbol == 'h' || symbol == 'H')) {
        return std::pair{Command::OBJECT_REVEAL, 0};
    }
    return {};
}

}

#endif
