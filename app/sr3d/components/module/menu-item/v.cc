/**
 * @file v.cc
 * @brief Size an actionable row from its translated label and selection mark.
 */

#include "v.h"
#include "../layout/v.h"
#include "../label/v.h"
#include "../icon/v.h"
#include "../action-layer/v.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Size an actionable row from its translated label and selection mark.
 * @param title Display caption.
 * @param icon Packaged vector glyph.
 * @param action Menu command.
 * @param selected Check state, or no value for commands without a check column.
 * @param iconSize Square icon slot in logical points. SVG aspect ratios are preserved.
 * @param enabled Unavailable actions retain their layout and are excluded from navigation.
 * @return Detached layout declaration.
 */
Node MenuItem(
    Key                 title,
    Key                 icon,
    const Click&        action,
    std::optional<bool> selected,
    float               iconSize,
    bool                enabled) {
    auto target = ActionLayer(title, action)
                      .Enabled(enabled)
                      .Attr("hover-background", "transparent")
                      .Attr("pressed-border-color", "transparent")
                      .Attr("focus-background", Tone("#552973d6", "#241964c6"))
                      .Attr("focus-ring-color", Tone("#b5d8ff", "#1964c6"));
    if (selected.value_or(false)) {
        target.Id("menu-current");
    }
    return Row(8)
        .Height(30)
        .PaddingHorizontal(8)
        .Radius(6)
        .Background(selected.value_or(false) ? kSelected : "transparent")
        .Opacity(enabled ? 1.f : .42f)
        .Attr("hover-background", enabled ? (selected.value_or(false) ? kSelected : kRowHover) : "transparent")
        .Transition()
        .Children(
            Icon(icon, iconSize),
            Label(title, kBodySize).Attr("text-vertical-align", "ink-center"),
            Build::If(selected.has_value(), [] { return Space(); }),
            Build::If(
                selected.has_value(),
                [&] {
                    return Build::Column().Width(15).Children(
                        Build::If(*selected, [] { return Icon("check", 15); }));
                }),
            std::move(target));
}

}
