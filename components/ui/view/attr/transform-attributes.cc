/**
 * @file transform-attributes.cc
 * @brief Parses affine transform functions and a relative transform origin.
 */

#include "transform-attributes.h"

#include "attributes.h"

#include <array>
#include <cmath>
#include <numbers>
#include <span>

namespace XOS::UI::Detail {
namespace {

/**
 * @brief Whitespace accepted as a CSS value separator.
 */
constexpr std::string_view kWhitespace = " \t\r\n\f";

/**
 * @brief Remove leading and trailing CSS whitespace.
 * @param value Borrowed text.
 * @return Trimmed view of the input.
 */
std::string_view Trim(std::string_view value) noexcept {
    const auto first = value.find_first_not_of(kWhitespace);
    return first == std::string_view::npos
               ? std::string_view{}
               : value.substr(first, value.find_last_not_of(kWhitespace) - first + 1);
}

/**
 * @brief Tokenize a single function's positional arguments without allocating.
 * @param value Function body.
 * @param tokens Bounded caller-supplied token buffer.
 * @return Populated token span or an empty span on invalid separators or overflow.
 */
std::span<std::string_view> ReadArguments(
    std::string_view            value,
    std::span<std::string_view> tokens) noexcept {
    value             = Trim(value);
    std::size_t count = 0;
    while (!value.empty()) {
        const auto token = value.substr(0, value.find_first_of(" \t\r\n\f,"));
        if (token.empty() || count == tokens.size()) {
            return {};
        }
        tokens[count++] = token;
        value           = Trim(value.substr(token.size()));
        if (value.starts_with(',')) {
            value = Trim(value.substr(1));
            if (value.empty()) {
                return {};
            }
        }
    }
    return tokens.first(count);
}

/**
 * @brief Read a translation in logical pixels.
 * @param value Finite CSS pixel length or equivalent unitless number.
 * @return Number of logical pixels, or empty if invalid.
 */
std::optional<float> ReadPixels(std::string_view value) noexcept {
    if (value.ends_with("px")) {
        value.remove_suffix(2);
    }
    return ParseNumber(value);
}

/**
 * @brief Convert a CSS angle to degrees for Skia.
 * @param value Degrees, radians, gradians or turns.
 * @return Degrees or no value for an invalid number or unit.
 */
std::optional<float> ReadAngle(std::string_view value) noexcept {
    constexpr std::pair<std::string_view, float> units[]{
        {"grad",                               .9f},
        { "deg",                               1.f},
        { "rad", 180.f / std::numbers::pi_v<float>},
        {"turn",                             360.f}
    };
    for (const auto& [unit, factor] : units) {
        if (value.ends_with(unit)) {
            if (const auto number = ParseNumber(value.substr(0, value.size() - unit.size()))) {
                const auto degrees = *number * factor;
                if (std::isfinite(degrees)) {
                    return degrees;
                }
            }
            return {};
        }
    }
    return ParseNumber(value);
}

/**
 * @brief Parse one affine function after tokenizing its arguments.
 * @param name CSS transform function name.
 * @param args Ordered argument tokens.
 * @return One affine matrix or no value for incorrect arguments.
 */
std::optional<SkMatrix> ParseFunction(
    std::string_view                  name,
    std::span<const std::string_view> args) noexcept {
    if (name == "matrix" && args.size() == 6) {
        std::array<float, 6> values{};
        for (std::size_t i = 0; i < args.size(); ++i) {
            const auto value = ParseNumber(args[i]);
            if (!value) {
                return {};
            }
            values[i] = *value;
        }
        return SkMatrix::MakeAll(
            values[0], values[2], values[4], values[1], values[3], values[5], 0, 0, 1);
    }
    if (args.empty() || args.size() > 2) {
        return {};
    }
    const bool paired = args.size() == 2;
    if (name == "rotate" && !paired) {
        if (const auto angle = ReadAngle(args[0])) {
            return SkMatrix::RotateDeg(*angle);
        }
    } else if (name == "translate" || (!paired && (name == "translateX" || name == "translateY"))) {
        const auto first  = ReadPixels(args[0]);
        const auto second = paired ? ReadPixels(args[1]) : std::optional(0.f);
        if (first && second) {
            return name == "translateY" ? SkMatrix::Translate(0, *first)
                                        : SkMatrix::Translate(*first, *second);
        }
    } else if (name == "scale" || (!paired && (name == "scaleX" || name == "scaleY"))) {
        const auto first  = ParseNumber(args[0]);
        const auto second = paired ? ParseNumber(args[1]) : first;
        if (first && second) {
            return SkMatrix::Scale(
                name == "scaleY" ? 1.f : *first, name == "scaleX" ? 1.f : *second);
        }
    } else if (name == "skew" || (!paired && (name == "skewX" || name == "skewY"))) {
        const auto first  = ReadAngle(args[0]);
        const auto second = paired ? ReadAngle(args[1]) : std::optional(0.f);
        if (first && second) {
            constexpr auto radians = std::numbers::pi_v<float> / 180.f;
            const auto     x       = name == "skewY" ? 0.f : std::tan(*first * radians);
            const auto     y       = std::tan((name == "skewY" ? *first : *second) * radians);
            SkMatrix       matrix;
            matrix.setSkew(x, y);
            return matrix;
        }
    }
    return {};
}

/**
 * @brief Parse one pivot axis with directional keywords or a CSS length.
 * @param value Axis token.
 * @param start Start-of-axis keyword.
 * @param end End-of-axis keyword.
 * @return Logical pixel/percent length or no value if invalid.
 */
std::optional<YGValue>
ReadOrigin(std::string_view value, std::string_view start, std::string_view end) noexcept {
    if (value == start || value == end || value == "center") {
        return YGValue{value == start ? 0.f : value == end ? 100.f : 50.f, YGUnitPercent};
    }
    if (value.ends_with('%')) {
        if (const auto number = ParseNumber(value.substr(0, value.size() - 1))) {
            return YGValue{*number, YGUnitPercent};
        }
    } else if (const auto pixels = ReadPixels(value)) {
        return YGValue{*pixels, YGUnitPoint};
    }
    return {};
}

}

/**
 * @brief Compose each transform in the order defined by a CSS transform list.
 * @param value Complete declarative transform value.
 * @return Finite affine matrix, or empty when any function is invalid.
 */
std::optional<SkMatrix> ParseTransform(std::string_view value) noexcept {
    value = Trim(value);
    if (value == "none") {
        return SkMatrix::I();
    }
    if (value.empty()) {
        return {};
    }
    auto result = SkMatrix::I();
    while (!value.empty()) {
        const auto open  = value.find('(');
        const auto close = value.find(')');
        if (open == std::string_view::npos || close == std::string_view::npos || close < open) {
            return {};
        }
        std::array<std::string_view, 6> tokens;
        const auto args      = ReadArguments(value.substr(open + 1, close - open - 1), tokens);
        const auto operation = ParseFunction(Trim(value.substr(0, open)), args);
        if (!operation) {
            return {};
        }
        result.preConcat(*operation);
        value = Trim(value.substr(close + 1));
    }
    return result.isFinite() ? std::optional(result) : std::nullopt;
}

/**
 * @brief Resolve horizontal and vertical transform origin tokens.
 * @param value Keyword, CSS pixel length or percentage for each axis.
 * @return Origin pair, with unspecified axes centered.
 */
std::optional<std::pair<YGValue, YGValue>> ParseTransformOrigin(std::string_view value) noexcept {
    std::array<std::string_view, 2> tokens;
    const auto                      args = ReadArguments(value, tokens);
    if (args.empty()) {
        return {};
    }
    auto horizontal = args[0];
    auto vertical   = args.size() == 2 ? args[1] : std::string_view("center");
    if (horizontal == "top" || horizontal == "bottom") {
        std::swap(horizontal, vertical);
    }
    const auto x = ReadOrigin(horizontal, "left", "right");
    const auto y = ReadOrigin(vertical, "top", "bottom");
    return x && y ? std::optional(std::pair(*x, *y)) : std::nullopt;
}

}
