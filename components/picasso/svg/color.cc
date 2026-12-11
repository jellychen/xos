/**
 * @file color.cc
 * @brief CSS solid color decoding for SVG paints.
 */

#include "style.h"

#include "number-list.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <string>

namespace XOS::Picasso::Detail {
namespace {

/**
 * @brief Packs 8-bit straight RGBA channels into a native integer.
 * @param red Red byte.
 * @param green Green byte.
 * @param blue Blue byte.
 * @param alpha Alpha byte.
 * @return Straight ARGB color.
 */
std::uint32_t PackColor(unsigned red, unsigned green, unsigned blue, unsigned alpha) noexcept {
    return (alpha << 24) | (red << 16) | (green << 8) | blue;
}

/**
 * @brief Parses a hex color with three, four, six, or eight digits.
 * @param value Hex digits after the number sign.
 * @return Straight ARGB color.
 */
std::uint32_t ReadHex(std::string_view value) {
    std::uint32_t color  = 0;
    const auto    result = std::from_chars(value.data(), value.data() + value.size(), color, 16);
    if (result.ec != std::errc{} || result.ptr != value.data() + value.size()) {
        InvalidSvg("SVG hexadecimal color contains an invalid digit");
    }
    switch (value.size()) {
    case 3: return PackColor((color >> 8) * 17, ((color >> 4) & 15) * 17, (color & 15) * 17, 255);
    case 4:
        return PackColor(
            (color >> 12) * 17,
            ((color >> 8) & 15) * 17,
            ((color >> 4) & 15) * 17,
            (color & 15) * 17);
    case 6:  return 0xff000000u | color;
    case 8:  return (color >> 8) | (color << 24);
    default: InvalidSvg("SVG hexadecimal color has an invalid length");
    }
}

/**
 * @brief Consumes and quantizes a functional color component.
 * @param value Remaining component list, advanced by one token.
 * @param alpha Whether unit values denote fractions instead of direct color channels.
 * @return Clamped component in [0, 255].
 */
unsigned ReadComponent(std::string_view& value, bool alpha) {
    value            = TrimSvg(value);
    const auto end   = value.find_first_of(",/ \r\n\t");
    auto       token = value.substr(0, end);
    value = end == std::string_view::npos ? std::string_view{} : TrimSvg(value.substr(end));
    const bool percent = token.ends_with('%');
    if (percent) {
        token.remove_suffix(1);
    }
    NumberList   number(token);
    const double result = number.Read();
    number.RequireEnd();
    const double maximum = percent ? 100.0 : alpha ? 1.0 : 255.0;
    return static_cast<unsigned>(std::lround(std::clamp(result, 0.0, maximum) * 255.0 / maximum));
}

/**
 * @brief Decodes legacy comma-separated or modern space-separated rgb and rgba values.
 * @param value Text inside the color function.
 * @param requireAlpha Whether the legacy rgba spelling requires a fourth component.
 * @return Straight ARGB color.
 */
std::uint32_t ReadRgb(std::string_view value, bool requireAlpha) {
    const unsigned red   = ReadComponent(value, false);
    const bool     comma = value.starts_with(',');
    if (comma) {
        value.remove_prefix(1);
    }
    const unsigned green = ReadComponent(value, false);
    if (comma) {
        if (!value.starts_with(',')) {
            InvalidSvg("SVG rgb color expected a comma");
        }
        value.remove_prefix(1);
    }
    const unsigned blue  = ReadComponent(value, false);
    unsigned       alpha = 255;
    if (!value.empty()) {
        if (!value.starts_with(comma ? ',' : '/')) {
            InvalidSvg("SVG rgb color has an invalid alpha separator");
        }
        value.remove_prefix(1);
        alpha = ReadComponent(value, true);
    } else if (comma && requireAlpha) {
        InvalidSvg("SVG rgba color expected an alpha component");
    }
    if (!value.empty()) {
        InvalidSvg("SVG rgb color has too many components");
    }
    return PackColor(red, green, blue, alpha);
}

}

/**
 * @brief Resolves a CSS color literal or named SVG color.
 * @param value Color text borrowed for the call.
 * @return Color in straight ARGB representation.
 */
std::uint32_t ReadSvgColor(std::string_view value) {
    value = TrimSvg(value);
    if (value.starts_with('#')) {
        return ReadHex(value.substr(1));
    }
    std::string name(value);
    for (char& character : name) {
        if (character >= 'A' && character <= 'Z') {
            character = static_cast<char>(character - 'A' + 'a');
        }
    }
    if (name.ends_with(')') && (name.starts_with("rgb(") || name.starts_with("rgba("))) {
        const bool alpha = name.starts_with("rgba(");
        const auto begin = alpha ? 5 : 4;
        return ReadRgb(std::string_view(name).substr(begin, name.size() - begin - 1), alpha);
    }
    if (name == "transparent") {
        return 0;
    }
    constexpr std::pair<std::string_view, std::uint32_t> kColors[] = {
        {         "aqua", 0x00ffff},
        {        "black", 0x000000},
        {         "blue", 0x0000ff},
        {         "cyan", 0x00ffff},
        {      "fuchsia", 0xff00ff},
        {         "gray", 0x808080},
        {        "green", 0x008000},
        {         "grey", 0x808080},
        {         "lime", 0x00ff00},
        {      "magenta", 0xff00ff},
        {       "maroon", 0x800000},
        {         "navy", 0x000080},
        {        "olive", 0x808000},
        {       "orange", 0xffa500},
        {       "purple", 0x800080},
        {"rebeccapurple", 0x663399},
        {          "red", 0xff0000},
        {       "silver", 0xc0c0c0},
        {         "teal", 0x008080},
        {        "white", 0xffffff},
        {       "yellow", 0xffff00},
    };
    const auto* found = std::ranges::lower_bound(
        kColors, name, {}, &std::pair<std::string_view, std::uint32_t>::first);
    if (found != std::end(kColors) && found->first == name) {
        return 0xff000000u | found->second;
    }
    InvalidSvg("SVG paint color or paint server is unsupported");
}

}
