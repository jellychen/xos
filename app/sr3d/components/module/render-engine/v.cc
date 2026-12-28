/**
 * @file v.cc
 * @brief Keep render method selection visible above the scrollable inspector.
 */

#include "v.h"

#include "../button/v.h"
#include "../layout/v.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Selecting the current engine also returns to its inspector without changing quality.
 * @param state Current quality and document selection.
 * @param send Document command channel.
 * @return Three equally sized, focusable controls.
 */
Node RenderEngine(const State& state, const Dispatch& send) {
    const auto item = [&](RenderTier tier, Key title, Key caption, Key icon) {
        const auto command  = tier == RenderTier::TRACE ? Command::TRACE : Command::RENDER;
        const bool selected = state.tier_ == tier;
        return Button(
                   caption, Bind(send, command, int(tier)), icon, selected ? kBlue : "transparent")
            .Id("tip-" + std::string(title))
            .Attr("accessibility-label", Translate(title))
            .Attr("raised", false)
            .Attr("text-overflow", "clip")
            .IconSize(14)
            .IconGap(4)
            .Height(30)
            .FontSize(kCaptionSize)
            .PaddingHorizontal(2)
            .Grow(1)
            .Attr("flex-basis", 0)
            .Radius(6);
    };
    return Row(2)
        .Id("render-engine")
        .Padding(4)
        .Height(38)
        .Radius(kPanelRadius)
        .Background(kPanel)
        .Attr("flex-shrink", 0)
        .Children(
            item(RenderTier::NORMAL, "@renderNormal", "@renderNormal", "cube"),
            item(RenderTier::HIGH, "@renderHigh", "@highShort", "diamond"),
            item(RenderTier::TRACE, "@traceSettings", "@traceShort", "aperture"));
}

}
