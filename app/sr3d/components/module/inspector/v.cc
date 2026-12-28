/**
 * @file v.cc
 * @brief Separate a fixed scene tree, scroll content and a pinned primary action.
 */

#include "v.h"
#include "../scroll-pane/v.h"
#include "../layout/v.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Separate a fixed scene tree, scroll content and a pinned primary action.
 * @param slots Named regions receiving controls for the active mode.
 * @return A detached declaration owned by the caller.
 */
Node Inspector(Slots& slots) {
    return Build::Column().Gap(kPanelGap).Height("100%").Children(
        std::move(slots.scene_),
        Build::If(slots.inspector_bar_.has_value(), [&] { return std::move(*slots.inspector_bar_); }),
        ScrollPane("properties")
            .Radius(kPanelRadius)
            .Grow(1)
            .Attr("flex-basis", 0)
            .Children(std::move(slots.properties_)),
        Build::If(slots.footer_.has_value(), [&] {
            return Build::Column()
                .Id("primary-action")
                .Background(kPanel)
                .Attr("box-shadow", "inset 0 0 0 0.5px #0dffffff")
                .PaddingHorizontal(12)
                .PaddingVertical(10)
                .Radius(kPanelRadius)
                .Children(std::move(*slots.footer_));
        }));
}

}
