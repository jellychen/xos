/**
 * @file coordinates.cc
 * @brief Resolves SVG coordinates, viewports, and transform lists.
 */

#include "coordinates.h"

#include "number-list.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace XOS::Picasso::Detail {
namespace {

/**
 * @brief Builds a rotation about the origin from SVG degrees.
 * @param angle Signed rotation in degrees.
 * @return Rotation matrix in SVG user coordinates.
 */
Affine Rotate(double angle) noexcept {
    const double radians = std::remainder(angle, 360.0) * (std::numbers::pi_v<double> / 180.0);
    const double cosine  = std::cos(radians);
    const double sine    = std::sin(radians);
    return {cosine, sine, -sine, cosine, 0, 0};
}

/**
 * @brief Converts an SVG transform function and arguments to a matrix.
 * @param name Case-sensitive SVG function name.
 * @param numbers Argument list cursor.
 * @return Matrix for the single function.
 */
Affine ReadTransformFunction(std::string_view name, NumberList& numbers) {
    if (name == "matrix") {
        return {
            numbers.Read(),
            numbers.Read(),
            numbers.Read(),
            numbers.Read(),
            numbers.Read(),
            numbers.Read(),
        };
    }
    if (name == "translate") {
        const double x = numbers.Read();
        const double y = numbers.Empty() ? 0.0 : numbers.Read();
        return {1, 0, 0, 1, x, y};
    }
    if (name == "scale") {
        const double x = numbers.Read();
        const double y = numbers.Empty() ? x : numbers.Read();
        return {x, 0, 0, y, 0, 0};
    }
    if (name == "rotate") {
        auto matrix = Rotate(numbers.Read());
        if (!numbers.Empty()) {
            const auto center = numbers.ReadPoint();
            const auto mapped = matrix.Map(center);
            matrix.tx_        = center.x_ - mapped.x_;
            matrix.ty_        = center.y_ - mapped.y_;
        }
        return matrix;
    }
    if (name == "skewX" || name == "skewY") {
        const double radians =
            std::remainder(numbers.Read(), 180.0) * (std::numbers::pi_v<double> / 180.0);
        const double tangent = std::tan(radians);
        return name == "skewX" ? Affine{1, 0, tangent, 1, 0, 0} : Affine{1, tangent, 0, 1, 0, 0};
    }
    InvalidSvg("SVG transform contains an unsupported function");
}

/**
 * @brief Converts an axis alignment token into an interpolation factor.
 * @param alignment Axis alignment with its x or Y prefix.
 * @return Zero for Min, half for Mid, or one for Max.
 */
double AlignmentFactor(std::string_view alignment) {
    alignment.remove_prefix(1);
    if (alignment == "Min") {
        return 0.0;
    }
    if (alignment == "Mid") {
        return 0.5;
    }
    if (alignment == "Max") {
        return 1.0;
    }
    InvalidSvg("SVG preserveAspectRatio contains an invalid alignment");
}

}

/**
 * @brief Resolves SVG user lengths, percentages, and CSS physical units at 96 dpi.
 * @param source Length token.
 * @param reference Axis extent for percentage lengths.
 * @return Length in user units.
 */
double ReadSvgLength(std::string_view source, double reference) {
    source       = TrimSvg(source);
    double scale = 1.0;
    if (source.ends_with('%')) {
        source.remove_suffix(1);
        scale = reference / 100.0;
    } else if (source.size() >= 2) {
        constexpr std::pair<std::string_view, double> kUnits[] = {
            {"px",         1.0},
            {"in",        96.0},
            {"cm", 96.0 / 2.54},
            {"mm", 96.0 / 25.4},
            {"pt", 96.0 / 72.0},
            {"pc",        16.0},
        };
        for (const auto& [unit, factor] : kUnits) {
            if (source.ends_with(unit)) {
                source.remove_suffix(unit.size());
                scale = factor;
                break;
            }
        }
    }
    NumberList   cursor(source);
    const double result = cursor.Read() * scale;
    cursor.RequireEnd();
    if (!std::isfinite(result)) {
        InvalidSvg("SVG length exceeds the coordinate range");
    }
    return result;
}

/**
 * @brief Reads a viewport source rectangle and rejects negative dimensions.
 * @param source ViewBox value.
 * @return ViewBox rectangle.
 */
Rect ReadSvgViewBox(std::string_view source) {
    NumberList cursor(source);
    const Rect box = {cursor.Read(), cursor.Read(), cursor.Read(), cursor.Read()};
    cursor.RequireEnd();
    if (box.width_ < 0.0 || box.height_ < 0.0) {
        InvalidSvg("SVG viewBox dimensions must be nonnegative");
    }
    return box;
}

/**
 * @brief Parses an SVG list and accumulates matrices in element-to-parent order.
 * @param source Transform attribute.
 * @return Combined affine transformation.
 */
Affine ReadSvgTransform(std::string_view source) {
    Affine result;
    source = TrimSvg(source);
    while (!source.empty()) {
        const auto open  = source.find('(');
        const auto close = source.find(')');
        if (open == std::string_view::npos || close == std::string_view::npos || close < open) {
            InvalidSvg("SVG transform expected a parenthesized argument list");
        }
        NumberList numbers(source.substr(open + 1, close - open - 1));
        result = ReadTransformFunction(TrimSvg(source.substr(0, open)), numbers).FollowedBy(result);
        numbers.RequireEnd();
        source = TrimSvg(source.substr(close + 1));
        if (source.starts_with(',')) {
            source = TrimSvg(source.substr(1));
            if (source.empty()) {
                InvalidSvg("SVG transform contains a trailing comma");
            }
        }
    }
    return result;
}

/**
 * @brief Resolves scale and alignment for an SVG viewport.
 * @param box Positive input viewport.
 * @param viewport Positive destination viewport.
 * @param aspect Aspect ratio attribute.
 * @return ViewBox-to-viewport mapping.
 */
Affine FitSvgViewport(Rect box, Rect viewport, std::string_view aspect) {
    double scaleX = viewport.width_ / box.width_;
    double scaleY = viewport.height_ / box.height_;
    double alignX = 0.0;
    double alignY = 0.0;
    aspect        = TrimSvg(aspect);
    if (aspect.starts_with("defer") && aspect.size() > 5 && IsSvgSpace(aspect[5])) {
        aspect = TrimSvg(aspect.substr(5));
    }
    if (aspect.empty()) {
        aspect = "xMidYMid";
    }
    const auto boundary  = aspect.find_first_of(" \r\n\t");
    const auto alignment = aspect.substr(0, boundary);
    const auto mode =
        boundary == std::string_view::npos ? std::string_view{} : TrimSvg(aspect.substr(boundary));
    if (!mode.empty() && mode != "meet" && mode != "slice") {
        InvalidSvg("SVG preserveAspectRatio expected meet or slice");
    }
    if (alignment != "none") {
        if (alignment.size() != 8 || alignment[0] != 'x' || alignment[4] != 'Y') {
            InvalidSvg("SVG preserveAspectRatio contains an invalid alignment");
        }
        const double scale = mode == "slice" ? std::max(scaleX, scaleY) : std::min(scaleX, scaleY);
        scaleX = scaleY = scale;
        alignX = (viewport.width_ - box.width_ * scale) * AlignmentFactor(alignment.substr(0, 4));
        alignY = (viewport.height_ - box.height_ * scale) * AlignmentFactor(alignment.substr(4));
    }
    return {
        scaleX,
        0.0,
        0.0,
        scaleY,
        viewport.x_ + alignX - box.x_ * scaleX,
        viewport.y_ + alignY - box.y_ * scaleY,
    };
}

}
