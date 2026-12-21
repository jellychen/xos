/**
 * @file transform-attributes.h
 * @brief Parses CSS-style affine transform attributes.
 */

#ifndef NXR_UI_VIEW_ATTR_TRANSFORM_ATTRIBUTES_H
#define NXR_UI_VIEW_ATTR_TRANSFORM_ATTRIBUTES_H

#include "include/core/SkMatrix.h"

#include <yoga/Yoga.h>

#include <optional>
#include <string_view>
#include <utility>

namespace XOS::UI::Detail {

/**
 * @brief Parse a two-dimensional CSS-style transform list.
 * @param value Matrix declaration, including the keyword none.
 * @return Affine matrix with the operations applied in CSS order, or empty on invalid input.
 */
[[nodiscard]] std::optional<SkMatrix> ParseTransform(std::string_view value) noexcept;

/**
 * @brief Parse an element-relative transform pivot.
 * @param value Keyword or one or two logical lengths or percentages.
 * @return Horizontal and vertical pivot, or empty on invalid input.
 */
[[nodiscard]] std::optional<std::pair<YGValue, YGValue>> ParseTransformOrigin(
    std::string_view value) noexcept;

}

#endif
