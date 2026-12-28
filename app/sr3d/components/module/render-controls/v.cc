/**
 * @file v.cc
 * @brief Present render options consistently from preview sampling to output size.
 */
#include "v.h"
#include "../toggle-cell/v.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Keep short, intrinsic-width option captions intact at fractional device scales.
 * @param label Option title or number.
 * @param icon SVG asset identifier.
 * @param action Command submitted by this option.
 * @param selected Current value.
 * @return A single segment with native pointer and keyboard feedback.
 */
Node RenderChoice(Key label, Key icon, const Click& action, bool selected) {
    return Button(label, action, icon, selected ? kBlue : "transparent")
        .Height(26)
        .FontSize(kCaptionSize)
        .IconSize(14)
        .IconGap(4)
        .Attr("text-overflow", "clip")
        .PaddingHorizontal(2)
        .Radius(5)
        .Grow(1)
        .Attr("flex-basis", 0);
}

/**
 * @brief Associate the switch animation with a stable localization key.
 * @param key Setting name.
 * @param flag Current value.
 * @param action Toggle intent.
 * @param icon Row SVG asset.
 * @return A keyboard accessible row with a named thumb.
 */
Node RenderToggle(Key key, bool flag, const Click& action, Key icon) {
    return ToggleCell(key, flag, action, icon, true, "render-knob-" + std::string(key));
}

}
