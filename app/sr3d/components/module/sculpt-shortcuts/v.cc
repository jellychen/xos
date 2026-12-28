/**
 * @file v.cc
 * @brief Access mask, face group and paint tools even when the brush rail is scrolled.
 */
#include "v.h"
#include "../layout/v.h"
#include "../button/v.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Keep localized labels and icons on the same baseline in the standalone row.
 * @param state Active brush.
 * @param send Window command publisher.
 * @param captions Expand to fill a dedicated inspector row.
 * @return The same actions and accessibility names for both layouts.
 */
Node SculptShortcuts(const State& state, const Dispatch& send, bool captions) {
    const auto action = [&](Key icon, Key caption, Key tip, const Click& click, bool selected) {
        if (!captions) {
            return Glyph(icon, tip, click, selected);
        }
        return Button(caption, click, icon, selected ? kBlue : "transparent")
            .Grow(1)
            .Attr("flex-basis", 0)
            .Attr("accessibility-label", Translate(tip))
            .FontSize(kCaptionSize)
            .Height(26)
            .PaddingHorizontal(2)
            .IconSize(14)
            .IconGap(5)
            .Radius(5);
    };
    auto row = Row(3);
    if (captions) {
        row.Width("100%").Padding(2).Radius(7).Background(Tone("#18181b", "#eef0f3"));
    }
    row.Children(
        action(
            "square-dashed",
            "@brush37",
            Translate(state.brush_ == 37 ? "@returnBrush" : "@brush37") + "  M",
            Bind(send, Command::TOGGLE_MASK),
            state.brush_ == 37)
            .Id("quick-mask"),
        action(
            "square-stack",
            "@quickGroups",
            "@brush38",
            Bind(send, Command::BRUSH, 38),
            state.brush_ == 38)
            .Id("quick-group"),
        action(
            "palette",
            "@quickPaint",
            "@paintColor",
            Bind(send, Command::BRUSH, state.PaintBrush() ? state.brush_ : 48),
            state.PaintBrush())
            .Id("quick-paint"));
    return row;
}
}
