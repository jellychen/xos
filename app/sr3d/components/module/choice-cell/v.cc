/**
 * @file v.cc
 * @brief Display a format or device with a secondary description.
 */

#include "v.h"
#include "../action-layer/v.h"
#include "../layout/v.h"
#include "../icon/v.h"
#include "../label/v.h"
#include "../button/v.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Display a format or device with a secondary description.
 * @param title Localized heading key.
 * @param subtitle Secondary caption.
 * @param icon Packaged SVG stem.
 * @param active Whether to highlight this item.
 * @param action Callback owned by the control.
 * @return A detached declaration owned by the caller.
 */
Node ChoiceCell(Key title, Key subtitle, Key icon, bool active, const Click& action) {
    return Build::Column()
        .Height(56)
        .Background(active ? kSelected : kField)
        .Radius(7)
        .Attr("box-shadow", "inset 0 0 0 0.5px #1affffff")
        .Children(
            Row(10).Height(56).PaddingHorizontal(12).Children(
                Icon(icon, 17),
                Build::Column()
                    .Grow(1)
                    .Attr("flex-basis", 0)
                    .Children(
                        Label(title, kBodySize, active ? Tone("#ffffff", "#174476") : kText)
                            .Attr("text-overflow", "ellipsis"),
                        Label(subtitle, kCaptionSize, active ? Tone("#f3f7ff", "#30577f") : kMuted)
                            .Attr("text-overflow", "ellipsis")),
                Build::If(active, [] { return Icon("check"); })),
            ActionLayer(title, action));
}

}
