/**
 * @file v.cc
 * @brief Provide a draggable title and native close action.
 */

#include "v.h"
#include "../layout/v.h"
#include "../label/v.h"
#include "../icon/v.h"
#include "../button/v.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Provide a draggable title and native close action.
 * @param title Localized heading key.
 * @param icon Packaged SVG stem.
 * @param action Callback owned by the control.
 * @return A detached declaration owned by the caller.
 */
Node WindowHeader(Key title, Key icon, const Click& action) {
    return Row(8).Height(46).PaddingHorizontal(20).WindowDrag().Children(
        Icon(icon, 18),
        Label(title, kDialogTitleSize),
        Space(),
        Glyph("close", "@close", action).Id("close"));
}

}
