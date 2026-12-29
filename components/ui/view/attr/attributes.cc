/**
 * @file attributes.cc
 * @brief Parses common XML-friendly scalar view attributes.
 */

#include "attributes.h"

#include <array>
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

    /*
     * Common point sizes and spacing fit exactly in a float. Avoid the decimal
     * parser on this path, but preserve its syntax and rounding for other tokens.
     */
    if (value.size() <= 6) {
        unsigned    integer = 0;
        std::size_t i       = 0;
        for (; i < value.size(); ++i) {
            const unsigned digit = static_cast<unsigned>(value[i] - '0');
            if (digit > 9) {
                break;
            }
            integer = integer * 10 + digit;
        }
        if (i == value.size()) {
            return static_cast<float>(integer);
        }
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

/**
 * @brief Read a space-separated point with normalized or percentage coordinates.
 * @param value Input text to decode.
 * @return The matching value, or no value if unavailable.
 */
std::optional<SkPoint> ParsePoint(std::string_view value) noexcept {
    constexpr std::string_view spaces    = " \t\r\n";
    const auto                 component = [&]() -> std::optional<float> {
        const auto start = value.find_first_not_of(spaces);
        if (start == std::string_view::npos) {
            return {};
        }
        value.remove_prefix(start);
        auto part = value.substr(0, value.find_first_of(spaces));
        value.remove_prefix(part.size());
        const bool percent = part.ends_with('%');
        if (percent) {
            part.remove_suffix(1);
        }
        auto number = ParseNumber(part);
        if (number && percent) {
            *number /= 100;
        }
        return number;
    };
    const auto x = component();
    const auto y = component();
    if (!x || !y || value.find_first_not_of(spaces) != std::string_view::npos) {
        return {};
    }
    return SkPoint::Make(*x, *y);
}

/**
 * @brief Parse sRGB layer and paint compositing operations.
 * @param value Input text to decode.
 * @return The matching value, or no value if unavailable.
 */
std::optional<SkBlendMode> ParseBlendMode(std::string_view value) noexcept {
    if (value == "normal") {
        return SkBlendMode::kSrcOver;
    }

    /*
     * Enum order is the same on raster and GPU surfaces.
     */
    static constexpr std::string_view modes[]{
        "clear",       "src",        "dst",        "src-over",   "dst-over",   "src-in",
        "dst-in",      "src-out",    "dst-out",    "src-atop",   "dst-atop",   "xor",
        "plus",        "modulate",   "screen",     "overlay",    "darken",     "lighten",
        "color-dodge", "color-burn", "hard-light", "soft-light", "difference", "exclusion",
        "multiply",    "hue",        "saturation", "color",      "luminosity"};
    static_assert(std::size(modes) == static_cast<unsigned>(SkBlendMode::kLastMode) + 1);
    for (std::size_t i = 0; i < std::size(modes); ++i) {
        if (value == modes[i]) {
            return static_cast<SkBlendMode>(i);
        }
    }
    return {};
}

}
