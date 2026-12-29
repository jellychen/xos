/**
 * @file box-shadow-attributes.cc
 * @brief Parses logical shadow lengths, inset markers and color functions.
 */

#include "box-shadow-attributes.h"

#include "attributes.h"
#include "common/strings/ascii.h"

#include <array>
#include <cmath>

namespace XOS::UI::Detail {
namespace {

/**
 * @brief Find the end of a token or layer, ignoring separators within a color function.
 * @param value Remaining declaration.
 * @param delimiters Characters that terminate the token or layer.
 * @return Offset of the delimiter or string size, or no value for an unclosed function.
 */
std::optional<std::size_t> FindDelimiter(std::string_view value, std::string_view delimiters) {
    std::size_t index = 0;
    while (index < value.size() && delimiters.find(value[index]) == std::string_view::npos) {
        if (value[index] == '(') {
            index = value.find(')', index + 1);
            if (index == std::string_view::npos) {
                return {};
            }
        }
        ++index;
    }
    return index;
}

/**
 * @brief Parse a project hex literal or a numeric CSS rgb/rgba color.
 * @param token Whole color token, including internal whitespace.
 * @return sRGB color with alpha or no value for invalid syntax.
 */
std::optional<SkColor> ParseShadowColor(std::string_view token) {
    const bool rgba = token.starts_with("rgba(");
    if ((!rgba && !token.starts_with("rgb(")) || !token.ends_with(')')) {
        return ParseColor(token);
    }
    token.remove_prefix(rgba ? 5 : 4);
    token.remove_suffix(1);
    const std::size_t       count = rgba ? 4 : 3;
    std::array<unsigned, 4> channels{0, 0, 0, 255};
    for (std::size_t index = 0; index < count; ++index) {
        const auto comma = token.find(',');
        const bool last  = index + 1 == count;
        if (last != (comma == std::string_view::npos)) {
            return {};
        }
        const auto  part    = Common::TrimAsciiWhitespace(token.substr(0, comma));
        const bool  percent = part.ends_with('%');
        const auto  number  = ParseNumber(percent ? part.substr(0, part.size() - 1) : part);
        const float limit   = percent ? 100 : index == 3 ? 1 : 255;
        if (!number || *number < 0 || *number > limit) {
            return {};
        }
        channels[index] = static_cast<unsigned>(std::lround(*number / limit * 255));
        if (!last) {
            token.remove_prefix(comma + 1);
        }
    }
    return SkColorSetARGB(channels[3], channels[0], channels[1], channels[2]);
}

/**
 * @brief Read one layer's lengths and optional color and inset marker.
 * @param value Text between top-level commas.
 * @return Layer specification or no value for incomplete or ambiguous input.
 */
std::optional<BoxShadow> ParseShadow(std::string_view value) {
    BoxShadow            shadow;
    std::array<float, 4> lengths{};
    std::size_t          count    = 0;
    bool                 hasColor = false;
    for (value = Common::TrimAsciiWhitespace(value); !value.empty();) {
        const auto end = FindDelimiter(value, " \t\r\n\v\f");
        if (!end) {
            return {};
        }
        auto token = value.substr(0, *end);
        value      = Common::TrimAsciiWhitespace(value.substr(*end));
        if (token == "inset" && !shadow.inset_) {
            shadow.inset_ = true;
        } else if (const auto color = ParseShadowColor(token); color && !hasColor) {
            shadow.color_ = *color;
            hasColor      = true;
        } else {
            if (token.ends_with("px")) {
                token.remove_suffix(2);
            }
            const auto length = ParseNumber(token);
            if (!length || count == lengths.size()) {
                return {};
            }
            lengths[count++] = *length;
        }
    }
    if (count < 2 || lengths[2] < 0) {
        return {};
    }
    shadow.offset_      = SkPoint::Make(lengths[0], lengths[1]);
    shadow.blur_radius_ = lengths[2];
    shadow.spread_      = lengths[3];
    return shadow;
}

}

/**
 * @brief Parse every layer before the caller changes any paint state.
 * @param value Attribute containing one or more shadow layers.
 * @return Complete shadow stack or no value for invalid input.
 */
std::optional<Common::SmallVector<BoxShadow, 4>> ParseInlineShadows(std::string_view value) {
    Common::SmallVector<BoxShadow, 4> result;
    if (Common::TrimAsciiWhitespace(value) == "none") {
        return result;
    }
    for (;;) {
        const auto end = FindDelimiter(value, ",");
        if (!end) {
            return {};
        }
        const auto shadow = ParseShadow(value.substr(0, *end));
        if (!shadow) {
            return {};
        }
        result.push_back(*shadow);
        if (*end == value.size()) {
            return result;
        }
        value.remove_prefix(*end + 1);
    }
}

/**
 * @brief Read a comma-separated shadow stack or the clearing value none.
 * @param value Borrowed input using logical lengths and color literals.
 * @return Parsed layers in front-to-back order, or no value for an invalid declaration.
 */
std::optional<std::vector<BoxShadow>> ParseBoxShadows(std::string_view value) {
    const auto layers = ParseInlineShadows(value);
    if (!layers) {
        return std::nullopt;
    }
    return std::vector<BoxShadow>(layers->begin(), layers->end());
}

}
