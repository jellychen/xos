/**
 * @file v.cc
 * @brief Compose flat inspector groups with a common edge, heading and content inset.
 */

#include "v.h"
#include "../section-header/v.h"
#include "../layout/v.h"
#include "components/ui/view/base/hairline.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Apply the common finish without accumulating extra layout borders.
 * @return An empty inspector surface.
 */
Node SectionSurface() {
    return Build::Column()
        .Background(kPanel)
        .Radius(kPanelRadius)
        .Attr("flex-shrink", 0)
        .Attr("box-shadow", Tone("inset 0 0 0 0.5px #0dffffff", "inset 0 0 0 0.5px #16233348"))
        .PaddingHorizontal(kPanelInset);
}

/**
 * @brief Keep essential actions and inspection results visible.
 * @param title Localized name or display text.
 * @param icon White SVG icon key.
 * @param content Body with its own row spacing.
 * @param accessory Optional controls aligned with the heading.
 * @return A permanently open panel.
 */
Node Section(Key title, Key icon, Node&& content, std::optional<Node> accessory) {
    return SectionSurface().Children(
        Row(5).Height(kSectionHeight).Children(SectionHeader(title, icon), std::move(accessory)),
        SectionRule(),
        Build::Column()
            .Attr("padding-top", 6)
            .Attr("padding-bottom", 10)
            .Children(std::move(content)));
}

/**
 * @brief Reserve a stable layout track and paint only one device pixel inside it.
 * @param vertical Use the short vertical rule between inline controls.
 * @return A low-contrast rule with no focus or input target.
 */
Node SectionRule(bool vertical) {
    const SkColor color = CurrentPalette().light_ ? 0x19132640 : 0x14ffffff;
    auto          host  = Build::Column().Attr("flex-shrink", 0);
    if (vertical) {
        host.Width(1).Height(8);
    } else {
        host.Height(1);
    }
    return host.OnCreate<UI::ElementGroup>([color, vertical](UI::ElementGroup& slot) {
        auto rule = std::make_shared<UI::Hairline>(color, vertical);
        if (vertical) {
            rule->SetHeight(8);
        }
        slot.AddChild(std::move(rule));
    });
}

}
