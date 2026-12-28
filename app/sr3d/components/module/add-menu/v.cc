/**
 * @file v.cc
 * @brief Present primitive choices as a compact dropdown.
 */

#include "v.h"
#include "../menu-item/v.h"
#include "../button/v.h"
#include <array>

namespace XOS::Sr3d::Detail {

/**
 * @brief Present primitive choices as a compact dropdown.
 * @param state Read-only presentation snapshot.
 * @param send Event sink copied into the declaration.
 * @return A detached declaration owned by the caller.
 */
Node AddMenu(const State& state, const Dispatch& send) {
    return Build::Column().Gap(2).Children(
        MenuItem("@cadNew", "cad-face", Bind(send, Command::SURFACE_NEW), std::nullopt, 14),
        Build::ForEach(std::array{0, 1, 2, 3, 4, 5, 6, 7}, [&](int index) {
            return MenuItem(
                "@shape" + std::to_string(index),
                "shape-" + std::to_string(index),
                Bind(send, Command::ADD, index),
                std::nullopt,
                12);
        }));
}

}
