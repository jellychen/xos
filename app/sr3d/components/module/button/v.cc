/**
 * @file v.cc
 * @brief Create accessible actions using the native button state machine.
 */

#include "v.h"
#include <array>

namespace XOS::Sr3d::Detail {

/**
 * @brief Capture the command by value so the layout can outlive its builder.
 * @param send Event sink copied into the declaration.
 * @param command Intent delivered to the owner.
 * @param value Current display value.
 * @return A callable retained by the button.
 */
Click Bind(const Dispatch& send, Command command, int value) {
    return [send, command, value]() { send(command, value); };
}

namespace {
/**
 * @brief Use native relief for opaque buttons and leave transparent controls flat.
 * @param key Catalog key or literal text.
 * @param action Callback owned by the control.
 * @param color Normal fill for this control.
 * @return A detached declaration owned by the caller.
 */
Node Surface(Key key, const Click& action, Key color) {
    /*
     * Explicit minima remove the default desktop button padding.
     */
    return Build::Button(Translate(key))
        .Height(30)
        .PaddingHorizontal(9)
        .PaddingVertical(0)
        .Attr("min-width", 0)
        .Attr("min-height", 0)
        .Attr("text-vertical-align", "ink-center")
        .FontSize(kBodySize)
        .Color(color == kBlue ? Tone("#ededee", "#ffffff") : kText)
        .Radius(6)
        .Attr("button-color", color)
        .Attr("raised", color != "transparent" && color != kPanel)
        .Attr("hover-background", color == kBlue ? kBlueHover : Tone("#414247", "#dde2e9"))
        .Attr("focus-background", color == kBlue ? kBlue : Tone("#384558", "#dee9f9"))
        .Attr("pressed-background", color == kBlue ? kBluePressed : Tone("#293443", "#cfdced"))
        .Attr("disabled-opacity", .42f)
        .Attr("border-width", .5f)
        .Attr("border-color", "transparent")
        .Attr("hover-border-color", "transparent")
        .Attr("pressed-border-color", "transparent")
        .Attr("focus-ring-width", .5f)
        .Attr("focus-ring-color", Tone("#ffffff", "#296dcc"))
        .Transition()
        .OnClick(action);
}
}

Node HitSurface(const Click& action) {
    return Surface("", action, "transparent");
}

Node Button(Key key, const Click& action, Key icon, Key color) {
    if (icon.empty()) {
        return Surface(key, action, color);
    }
    return Surface(key, action, color)
        .Attr("svg-icon", LoadIconSource(icon, color == kBlue ? SK_ColorWHITE : CurrentPalette().glyph_))
        .Attr("icon-color", color == kBlue ? "#ffffff" : Tone("#ffffff", "#282d35"))
        .IconSize(16)
        .IconGap(6);
}

Node AxisButton(int axis, const Click& action, Key color) {
    constexpr std::array icons{"axis-x", "axis-y", "axis-z"};
    return Button("", action, icons.at(axis), color)
        .PaddingHorizontal(0)
        .Attr("accessibility-label", std::string(1, "XYZ"[axis]));
}

/**
 * @brief Use shaped text so the digits follow the selected application typeface.
 * @param value Live subdivision level.
 * @param action Callback owned by the segment.
 * @param active Whether this segment represents the applied preview.
 * @return Equal-width text control with native hover, press and focus states.
 */
Node LevelButton(int value, const Click& action, bool active) {
    return Surface(std::to_string(value), action, active ? kBlue : "transparent")
        .Height(26)
        .PaddingHorizontal(0)
        .Grow(1)
        .Attr("flex-basis", 0)
        .Attr("text-align", "center")
        .Attr("hover-border-color", "transparent")
        .Color(active ? "#ffffff" : Tone("#d5d5da", "#3e4754"))
        .Radius(5);
}

Node NumberButton(int value, const Click& action, Key color) {
    const auto digit = std::to_string(value);
    return Button("", action, "number-" + digit, color)
        .PaddingHorizontal(0)
        .Attr("accessibility-label", digit);
}

/**
 * @brief Provide an icon-only control with an accessible action name.
 * @param icon Packaged SVG stem.
 * @param label Accessible caption key.
 * @param action Callback owned by the control.
 * @param active Whether to highlight this item.
 * @return A detached declaration owned by the caller.
 */
Node Glyph(Key icon, Key label, const Click& action, bool active) {
    return Button("", action, icon, active ? kBlue : "transparent")
        .PaddingHorizontal(0)
        .Width(30)
        .Attr("accessibility-label", Translate(label));
}

/**
 * @brief Emphasize the primary action of a panel.
 * @param key Catalog key or literal text.
 * @param icon Packaged SVG stem.
 * @param action Callback owned by the control.
 * @return A detached declaration owned by the caller.
 */
Node Primary(Key key, Key icon, const Click& action) {
    return Button(key, action, icon, kBlue)
        .Height(34)
        .PaddingHorizontal(16)
        .Attr("min-width", 92)
        .Radius(7);
}

/**
 * @brief Keep rail hit targets stationary while the selected background moves.
 * @param icon SVG resource stem, or empty when the caller supplies an icon view.
 * @param label Accessible name.
 * @param action Window-local action.
 * @param selected Whether the shared blue indicator is beneath this target.
 * @return Transparent action with native hover, press and keyboard focus.
 */
Node RailButton(Key icon, Key label, const Click& action, bool selected) {
    auto control = Glyph(icon, label, action, false);
    if (selected && !icon.empty()) {
        control.Attr("svg-icon", LoadIconSource(icon, SK_ColorWHITE))
            .Attr("icon-color", "#ffffff");
    }
    return control
        .Attr("hover-background", selected ? "#21ffffff" : Tone("#39393e", "#dde2e9"))
        .Attr("focus-background", selected ? "#1fffffff" : Tone("#36363a", "#cfdced"))
        .Attr("pressed-background", selected ? "#23000000" : Tone("#49494d", "#dde2e9"));
}

}
