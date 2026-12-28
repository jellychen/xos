/**
 * @file v.cc
 * @brief Link a diagnostic category to its focused inspection state.
 */

#include "v.h"
#include "../layout/v.h"
#include "../label/v.h"
#include "../icon/v.h"
#include "../action-layer/v.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Link a diagnostic category to its focused inspection state.
 * @param key Catalog key or literal text.
 * @param subtitle Secondary caption.
 * @param icon Packaged SVG stem.
 * @param ink Defect count color.
 * @param action Callback owned by the control.
 * @param active Whether the dashboard is following this row.
 * @return A detached declaration owned by the caller.
 */
Node DiagnosisCell(Key key, Key subtitle, Key icon, Key ink, const Click& action, bool active) {
    const bool pending     = subtitle == "—";
    const bool clear       = subtitle == "0";
    const bool interactive = !pending && !clear && bool(action);
    auto       row         = Row(8).Height(28).PaddingHorizontal(6).Children(
        Icon(clear ? "circle-check" : icon, 15).Opacity(pending ? .76f : 1.f),
        Label(key, kBodySize, pending ? Tone("#c7c7cd", "#3e4754") : kText)
            .Grow(1)
            .Attr("flex-basis", 0)
            .Attr("text-overflow", "ellipsis"));
    if (pending) {
        row.Children(Label("—", kCaptionSize, Tone("#96979e", "#6b737e"), "center").Width(24));
    } else {
        row.Children(Label(subtitle, kCaptionSize, active || clear ? kText : ink, "center")
                         .Attr("min-width", 24)
                         .Attr("text-vertical-align", "ink-center")
                         .PaddingHorizontal(6)
                         .Height(18)
                         .Radius(5)
                         .Background(active ? Tone("#30000000", "#180e386e") : clear ? kField : Tone("#203758", "#dee9f9")));
    }
    if (interactive) {
        row.Radius(6)
            .Background(active ? kSelected : "transparent")
            .Children(
                Icon(active ? "focus" : "chevron-right", active ? 14 : 12),
                ActionLayer(key, action).Radius(6).Attr("hover-background", Tone("#1affffff", "#20243d5a")));
    }
    return row;
}

}
