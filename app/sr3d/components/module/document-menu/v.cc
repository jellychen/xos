/**
 * @file v.cc
 * @brief Offer model and image output independently.
 */

#include "v.h"
#include "../menu-item/v.h"
#include "../mode-label/v.h"
#include "../button/v.h"
#include <array>

namespace XOS::Sr3d::Detail {

/**
 * @brief Offer model and image output independently.
 * @param state Read-only presentation snapshot.
 * @param send Event sink copied into the declaration.
 * @return A detached declaration owned by the caller.
 */
Node DocumentMenu(const State& state, const Dispatch& send) {
    return Build::Column().Gap(2).Children(
        MenuItem("@projectOpen", "folder-open", Bind(send, Command::PROJECT_OPEN), std::nullopt),
        MenuItem("@projectSave", "save", Bind(send, Command::PROJECT_SAVE), std::nullopt),
        MenuItem("@projectAs", "save", Bind(send, Command::PROJECT_SAVE_AS), std::nullopt),
        MenuItem("@projectRecover", "undo2", Bind(send, Command::PROJECT_RECOVER), std::nullopt),
        MenuItem(
            "@export", "box", Bind(send, Command::EXPORT), std::nullopt, 16, state.CanExport()),
        MenuItem(
            "@imageExport",
            "camera",
            Bind(send, Command::IMAGE),
            std::nullopt,
            16,
            state.ViewportReady() && state.CanExport()),
        MenuItem("@batch", "square-stack", Bind(send, Command::PLANS), std::nullopt));
}

}
