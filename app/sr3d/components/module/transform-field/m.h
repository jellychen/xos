/**
 * @file m.h
 * @brief Validate numeric drafts and define the drag rate in display units.
 */

#ifndef APP_SR3D_COMPONENTS_MODULE_TRANSFORM_FIELD_M_H
#define APP_SR3D_COMPONENTS_MODULE_TRANSFORM_FIELD_M_H

#include "app/sr3d/event/transform.h"

#include <charconv>
#include <cmath>
#include <optional>
#include <string_view>

namespace XOS::Sr3d::Detail {

/**
 * @brief Keep partial, non-finite and non-positive dimension drafts out of the scene.
 * @param property Axis property being edited.
 * @param text Decimal text without unit decoration.
 * @return A finite scalar, or no value while the user is still typing.
 */
[[nodiscard]] inline std::optional<float> ParseTransform(
    TransformEdit::Property property,
    std::string_view        text) noexcept {
    if (text.starts_with('+')) {
        text.remove_prefix(1);
        if (text.starts_with('-')) {
            return {};
        }
    }
    if (text.empty()) {
        return {};
    }
    float      value  = 0;
    const auto end    = text.data() + text.size();
    const auto parsed = std::from_chars(text.data(), end, value, std::chars_format::fixed);
    using Property    = TransformEdit::Property;
    if (parsed.ec != std::errc{} || parsed.ptr != end || !std::isfinite(value) ||
        ((property == Property::SCALE || property == Property::SIZE) && value <= 0)) {
        return {};
    }
    return value;
}

/**
 * @brief Convert a logical pointer delta into a display-unit delta.
 * @param property Row defining the rate.
 * @param fine Whether the user held Shift.
 * @return Increment per logical point, independent of the screen pixel ratio.
 */
[[nodiscard]] constexpr float TransformStep(TransformEdit::Property property, bool fine) noexcept {
    using Property   = TransformEdit::Property;
    const float step = property == Property::SCALE      ? .01f
                       : property == Property::ROTATION ? .5f
                                                        : .25f;
    return fine ? step * .1f : step;
}

}

#endif
