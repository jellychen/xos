/**
 * @file v.cc
 * @brief Switch between the four workspaces.
 */

#include "v.h"
#include "../menu-item/v.h"
#include "../mode-label/v.h"
#include "../button/v.h"
#include "../label/v.h"
#include "../layout/v.h"
#include <array>

namespace XOS::Sr3d::Detail {

/**
 * @brief Switch between the four workspaces.
 * @param state Read-only presentation snapshot.
 * @param send Event sink copied into the declaration.
 * @return A detached declaration owned by the caller.
 */
Node ModeMenu(const State& state, const Dispatch& send) {
    const bool canSculpt = state.CanEdit() && !state.HasSurface();
    const bool canEdit   = state.CanEdit() && !state.HasSculptLevels();
    auto       list      = Build::Column().Gap(2);
    for (Mode mode : {Mode::OBJECT, Mode::EDIT, Mode::SCULPT, Mode::RENDER}) {
        const bool enabled = mode == Mode::EDIT ? canEdit : mode != Mode::SCULPT || canSculpt;
        const auto action  = state.mode_ == mode && state.page_ == Page::OBJECT
                                 ? Bind(send, Command::DISMISS)
                                 : Bind(send, Command::MODE, static_cast<int>(mode));
        list.Children(
            MenuItem(ModeTitle(mode), ModeIcon(mode), action, state.mode_ == mode, 16, enabled)
                .Id("mode-" + std::to_string(static_cast<int>(mode))));
    }
    if (!canEdit) {
        list.Children(
            Divider(),
            Label(canSculpt ? "@levelsHint" : "@singleMesh", kCaptionSize, kMuted)
                .PaddingHorizontal(8)
                .PaddingVertical(5)
                .Attr("wrap", true)
                .Attr("max-width", 204)
                .Height("auto"));
    }
    return list;
}

}
