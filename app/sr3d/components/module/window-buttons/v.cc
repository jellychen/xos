/**
 * @file v.cc
 * @brief Expose native window frame actions.
 */

#include "v.h"
#include "../button/v.h"
#include "../layout/v.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Expose native window frame actions.
 * @param send Event sink copied into the declaration.
 * @return A detached declaration owned by the caller.
 */
Node WindowButtons(const Dispatch& send) {
    return Row(4).Children(
        Glyph("minimize", "@minimize", Bind(send, Command::MINIMIZE)),
        Glyph("maximize", "@maximize", Bind(send, Command::ZOOM)),
        Glyph("close", "@close", Bind(send, Command::CLOSE)));
}

}
