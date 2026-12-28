/**
 * @file v.cc
 * @brief Offer object selection actions or filter the workspace by type.
 */

#include "v.h"
#include "../menu-item/v.h"
#include "../layout/v.h"
#include "../label/v.h"
#include "../icon/v.h"
#include "../action-layer/v.h"
#include "../button/v.h"
#include <algorithm>

namespace XOS::Sr3d::Detail {

/**
 * @brief Offer object selection actions or filter the workspace by type.
 * @param state Read-only presentation snapshot.
 * @param send Event sink copied into the declaration.
 * @return A detached declaration owned by the caller.
 */
Node SceneFilterMenu(const State& state, const Dispatch& send) {
    if (state.mode_ == Mode::OBJECT && state.page_ == Page::OBJECT) {
        // Keep shortcuts in their own trailing column, independent of translated label width.
        const auto action = [&](Key label, Key icon, Command command, Key shortcut, bool enabled) {
            const bool available = enabled && state.ObjectReady() && !state.RepairActive();
            return Row(8)
                .Height(30)
                .PaddingHorizontal(8)
                .Radius(6)
                .Opacity(available ? 1.f : .42f)
                .Attr("hover-background", available ? kRowHover : "transparent")
                .Transition()
                .Children(
                    Icon(icon, 16),
                    Label(label, kBodySize),
                    Space(),
                    Label(shortcut, kCaptionSize, kMuted, "right"),
                    ActionLayer(label, Bind(send, command))
                        .Enabled(available)
                        .Attr("hover-background", "transparent")
                        .Attr("focus-background", Tone("#552973d6", "#241964c6"))
                        .Attr("focus-ring-color", Tone("#b5d8ff", "#1964c6")));
        };
#ifdef __APPLE__
        constexpr Key invert = "⌘I", clear = "⌥A", reveal = "⌥H";
#else
        constexpr Key invert = "Ctrl+I", clear = "Alt+A", reveal = "Alt+H";
#endif
        const bool movable = state.HasMovableObjects();
        const bool hidden  = std::ranges::any_of(state.objects_, &SceneObject::hidden_);
        return Build::Column().Gap(2).Children(
            action("@meshAll", "select-area", Command::OBJECT_ALL, "A", movable),
            action("@meshInvert", "mask-invert", Command::OBJECT_INVERT, invert, movable),
            action(
                "@deselectAll",
                "deselect-all",
                Command::DESELECT_ALL,
                clear,
                !state.selected_objects_.empty() || state.LampSelected() || !state.scene_extra_.empty()),
            Divider(),
            action(
                state.ObjectSolo() ? "@exitSolo" : "@soloSelection",
                "scan-eye",
                Command::OBJECT_SOLO,
                "/",
                state.ObjectSolo() || state.CanRemoveSelection()),
            action(
                "@hideSelected", "eye-off", Command::OBJECT_HIDE, "", state.CanRemoveSelection()),
            action(
                "@revealAll", "eye", Command::OBJECT_REVEAL, reveal, hidden || state.ObjectSolo()));
    }
    return Build::Column().Gap(2).Children(
        MenuItem("@allObjects", "list-filter", Bind(send, Command::FILTER, 0), state.filter_ == 0),
        MenuItem("@mesh", "mesh", Bind(send, Command::FILTER, 1), state.filter_ == 1),
        MenuItem("@light", "lightbulb", Bind(send, Command::FILTER, 2), state.filter_ == 2));
}

}
