/**
 * @file v.cc
 * @brief Share decoded brush previews across controls on the same UI thread.
 */

#include "v.h"

#include "../button/v.h"
#include "components/ui/view/controller/basic/button.h"
#include "components/ui/view/controller/basic/svg.h"

#include <memory>
#include <string>
#include <utility>

namespace XOS::Sr3d::Detail {

namespace {

/**
 * @brief Use the bounded SVG cache, including the native reader fallback.
 * @param icon Mounted preview or privately owned button image.
 * @param index Stable brush identifier.
 * @return True if either loader supplied a brush thumbnail.
 */
bool LoadStamp(UI::SvgView& icon, int index) {
    static const auto      directory = FindAssets() / "icons";
    const auto             name      = "brush-" + std::to_string(index);
    const auto             path      = (directory / (name + ".svg")).u8string();
    const std::string_view source(reinterpret_cast<const char*>(path.data()), path.size());
    return icon.LoadBundledFile(source) || icon.SetSvg(LoadIconSource(name, SK_ColorWHITE));
}

}

/** @brief Pair the same cached stamp with a localized name in the library. */
Node NamedBrush(int index, const Click& action, bool selected) {
    const auto title = "@brush" + std::to_string(index);
    return Button(title, action, {}, selected ? kBlue : "transparent")
        .Height(38)
        .PaddingHorizontal(6)
        .IconSize(26)
        .IconGap(7)
        .Attr("tooltip", Translate(title))
        .Attr("icon-color", "original")
        .Attr("text-align", "left")
        .OnCreate<UI::Button>([index](UI::Button& button) {
            auto icon = std::make_unique<UI::SvgView>();
            if (LoadStamp(*icon, index)) {
                button.SetIconView(std::move(icon));
            }
        });
}

/**
 * @brief Present a non-interactive brush thumbnail using the same source as the tool rail.
 * @param index Stable brush identifier.
 * @param size Side length in logical points.
 * @return A detached preview without a focus or pointer target.
 */
Node BrushStamp(int index, float size) {
    return Build::View("SvgView").Width(size).Height(size).OnCreate<UI::SvgView>(
        [index](UI::SvgView& icon) {
            if (!LoadStamp(icon, index)) {
                static_cast<void>(icon.SetSvg(LoadIconSource("brush", SK_ColorWHITE)));
            }
        });
}

/**
 * @brief Bind a brush command and load the immutable preview only when mounted.
 * @param index Stable brush ID used for the filename and command.
 * @param title Localized tooltip or translation key.
 * @param send Document command publisher.
 * @param selected Whether the rail already draws the active background.
 * @return Independent button view sharing a cached SVG document.
 */
Node BrushButton(int index, Key title, const Dispatch& send, bool selected) {
    return RailButton({}, title, Bind(send, Command::BRUSH, index), selected)
        .Attr("icon-color", "original")
        .OnCreate<UI::Button>([index](UI::Button& button) {
            auto icon = std::make_unique<UI::SvgView>();
            if (LoadStamp(*icon, index)) {
                button.SetIconView(std::move(icon));
            } else {
                static_cast<void>(button.SetSvgIcon(LoadIconSource("brush", SK_ColorWHITE)));
            }
        });
}

}
