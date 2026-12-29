/**
 * @file attributes.h
 * @brief Parses portable string attributes shared by view types.
 */

#ifndef NXR_UI_VIEW_ATTR_ATTRIBUTES_H
#define NXR_UI_VIEW_ATTR_ATTRIBUTES_H

#include "include/core/SkColor.h"
#include "include/core/SkBlendMode.h"
#include "include/core/SkPoint.h"

#include <optional>
#include <string_view>

namespace XOS::UI::Detail {

/**
 * @brief Read a finite decimal number.
 * @param value Entire attribute token, using a period as the decimal separator.
 * @return Parsed number or no value on error.
 */
[[nodiscard]] std::optional<float> ParseNumber(std::string_view value) noexcept;

/**
 * @brief Read a Boolean token.
 * @param value Attribute token, either true or false.
 * @return Parsed Boolean or no value on error.
 */
[[nodiscard]] std::optional<bool> ParseBoolean(std::string_view value) noexcept;

/**
 * @brief Read an sRGB color from a hexadecimal attribute.
 * @param value Color in #RRGGBB or #AARRGGBB form, or transparent.
 * @return Parsed color or no value on error.
 */
[[nodiscard]] std::optional<SkColor> ParseColor(std::string_view value) noexcept;

/**
 * @brief Read a space-separated point with normalized or percentage coordinates.
 * @param value Input text to decode.
 * @return The matching value, or no value if unavailable.
 */
[[nodiscard]] std::optional<SkPoint> ParsePoint(std::string_view value) noexcept;

/**
 * @brief Parse sRGB layer and paint compositing operations.
 * @param value Input text to decode.
 * @return The matching value, or no value if unavailable.
 */
[[nodiscard]] std::optional<SkBlendMode> ParseBlendMode(std::string_view value) noexcept;

}

#endif
