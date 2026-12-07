/**
 * @file attributes.cc
 * @brief Parses common XML-friendly scalar view attributes.
 */

#include "attributes.h"

#include <charconv>
#include <cmath>

namespace XOS::UI::Detail {

/**
 * @brief Parse a finite scalar using locale-independent decimal syntax.
 * @param value Entire attribute token.
 * @return Finite scalar or no value for invalid input.
 */
std::optional<float> ParseNumber(std::string_view value) noexcept {
    if (value.empty()) {
        return {};
    }
    float       parsed = 0;
    const auto* end    = value.data() + value.size();
    const auto  result = std::from_chars(value.data(), end, parsed);
    if (result.ec != std::errc{} || result.ptr != end || !std::isfinite(parsed)) {
        return {};
    }
    return parsed;
}

/**
 * @brief Recognize the two Boolean attribute values.
 * @param value Borrowed attribute token.
 * @return Parsed value or no value for other input.
 */
std::optional<bool> ParseBoolean(std::string_view value) noexcept {
    if (value == "true") {
        return true;
    }
    if (value == "false") {
        return false;
    }
    return {};
}

/**
 * @brief Convert an explicit hexadecimal token to the Skia ARGB representation.
 * @param value Hexadecimal token or transparent.
 * @return Skia color or no value for malformed input.
 */
std::optional<SkColor> ParseColor(std::string_view value) noexcept {
    if (value == "transparent") {
        return SK_ColorTRANSPARENT;
    }
    if (!value.starts_with('#') || (value.size() != 7 && value.size() != 9)) {
        return {};
    }
    value.remove_prefix(1);
    SkColor     parsed = 0;
    const auto* end    = value.data() + value.size();
    const auto  result = std::from_chars(value.data(), end, parsed, 16);
    if (result.ec != std::errc{} || result.ptr != end) {
        return {};
    }
    return value.size() == 6 ? parsed | 0xff000000u : parsed;
}

}
