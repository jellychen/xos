/**
 * @file v.cc
 * @brief Use one full-row target for a setting and its switch.
 */

#include "v.h"
#include "../action-layer/v.h"
#include "../icon/v.h"
#include "../label/v.h"
#include "../layout/v.h"

#include <cmath>

namespace XOS::Sr3d::Detail {

namespace {

/** @brief Travel within a 29 pt track with two 2 pt insets and a 12 pt thumb. */
constexpr float kTravel = 13;

/**
 * @brief The track tint and thumb share one presentation value even mid-reversal.
 * @param track Non-interactive artwork within the row.
 * @param fraction Visible fraction of the distance from off to on.
 */
void PositionMark(UI::ElementGroup& track, float fraction) {
    const auto parts = track.GetChildren();
    parts.front()->SetOpacity(fraction);
    parts.back()->SetTransform(SkMatrix::Translate(kTravel * fraction, 0));
}

}

/**
 * @brief Match the last visible sample instead of restarting at a logical endpoint.
 * @param previous Outgoing artwork.
 * @param current Newly mounted artwork.
 */
void TransitionMark(const UI::ElementGroup& previous, UI::ElementGroup& current) {
    const float from     = previous.GetChildren().front()->GetOpacity();
    const float to       = current.GetChildren().front()->GetOpacity();
    const float distance = std::abs(to - from);
    if (distance < .01f) {
        return;
    }
    PositionMark(current, from);
    const auto duration = std::chrono::milliseconds(std::lround(75 + 80 * distance));
    const auto curve    = UI::Easing::CubicBezier(.23, .72, .22, 1).value_or(UI::Easing::EaseOut());
    if (!current.Animate(duration, curve, [from, to](UI::Element& target, double progress) {
            PositionMark(
                static_cast<UI::ElementGroup&>(target), std::lerp(from, to, float(progress)));
        })) {
        PositionMark(current, to);
    }
}

/**
 * @brief Draw the switch using the committed setting, including its off position.
 * @param flag Current setting.
 * @param thumb Optional identifier for local switch motion.
 * @return A non-interactive indicator for the enclosing control.
 */
Node SwitchMark(bool flag, Key thumb) {
    auto knob = Build::Column().Width(12).Height(12).Radius(6).Background("#ffffff");
    if (!thumb.empty()) {
        knob.Id(thumb);
    }
    return Row(0)
        .Id(std::string(kTogglePrefix) + std::string(thumb))
        .Height(16)
        .Width(29)
        .Radius(8)
        .PaddingHorizontal(2)
        .Background(Tone("#53545a", "#a2abb7"))
        .Attr("box-shadow", "inset 0 0 0 0.5px #22ffffff")
        .Children(
            Build::Column()
                .Attr("position", "absolute")
                .Attr("left", 0)
                .Attr("top", 0)
                .Width(29)
                .Height(16)
                .Radius(8)
                .Background(kBlue),
            std::move(knob))
        .OnCreate<UI::ElementGroup>(
            [flag](UI::ElementGroup& track) { PositionMark(track, flag ? 1.f : 0.f); });
}

/**
 * @brief Let keyboard and pointer activation use the same command.
 * @param key Localized property name.
 * @param flag Current setting.
 * @param action Command for the whole row.
 * @param icon Optional supporting SVG.
 * @param enabled Whether activation is possible.
 * @param thumb Optional identifier for local switch motion.
 * @return A single accessible button with a right-aligned switch.
 */
Node ToggleCell(Key key, bool flag, const Click& action, Key icon, bool enabled, Key thumb) {
    const auto name = Translate(key) + " · " + Translate(flag ? "@settingOn" : "@settingOff");
    // A bare "@..." in an attribute is parsed as a localization request.
    const auto marker = thumb.empty() ? "setting-" + std::string(key) : std::string(thumb);
    return Row(7)
        .Height(29)
        .Opacity(enabled ? 1.f : .55f)
        .Children(
            Build::If(!icon.empty(), [&] { return Icon(icon, 14); }),
            Label(key, kBodySize, flag ? kText : Tone("#c7c7cc", "#3e4754"))
                .Attr("text-overflow", "ellipsis")
                .Grow(1)
                .Attr("flex-basis", 0),
            SwitchMark(flag, marker),
            ActionLayer(name, action).Enabled(enabled));
}

}
