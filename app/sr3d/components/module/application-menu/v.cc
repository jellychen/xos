/**
 * @file v.cc
 * @brief Route license, about and edition windows.
 */

#include "v.h"
#include "../menu-item/v.h"
#include "../mode-label/v.h"
#include "../button/v.h"
#include <array>

namespace XOS::Sr3d::Detail {

/**
 * @brief Route license, about and edition windows.
 * @param state Read-only presentation snapshot.
 * @param send Event sink copied into the declaration.
 * @return A detached declaration owned by the caller.
 */
Node ApplicationMenu(const State& state, const Dispatch& send) {
    return Build::Column().Gap(2).Children(
        MenuItem("@activate", "key-round", Bind(send, Command::ACTIVATE), std::nullopt),
        MenuItem("@plans", "diamond", Bind(send, Command::PLANS), std::nullopt),
        MenuItem("@fontPicker", "type", Bind(send, Command::FONT_PICKER), std::nullopt),
        MenuItem("@about", "info", Bind(send, Command::ABOUT), std::nullopt));
}

}
