/**
 * @file gradient-source.cc
 * @brief Resolves SVG gradient geometry, stop precedence and coordinate units.
 */

#include "gradient-source.h"

#include "coordinates.h"
#include "number-list.h"
#include "style.h"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <vector>

namespace XOS::Picasso::Detail {
namespace {

/**
 * @brief Returns a presentation value with a single inline CSS property override.
 * @param node Stop element borrowing its style attribute.
 * @param name Property name.
 * @param fallback Property value without a local declaration.
 * @return Computed token valid while the XML node exists.
 */
std::string_view
StopProperty(const XmlNode& node, std::string_view name, std::string_view fallback) {
    auto result   = TrimSvg(node.Attribute(name).value_or(fallback));
    auto style    = node.Attribute("style").value_or("");
    bool priority = false;
    while (!style.empty()) {
        const auto end         = style.find(';');
        const auto declaration = TrimSvg(style.substr(0, end));
        style = end == std::string_view::npos ? std::string_view{} : style.substr(end + 1);
        const auto delimiter = declaration.find(':');
        if (delimiter == std::string_view::npos ||
            TrimSvg(declaration.substr(0, delimiter)) != name) {
            continue;
        }
        auto                       value      = TrimSvg(declaration.substr(delimiter + 1));
        constexpr std::string_view kImportant = "!important";
        const bool                 important  = value.ends_with(kImportant);
        if (important || !priority) {
            result = important ? TrimSvg(value.substr(0, value.size() - kImportant.size())) : value;
            priority = important;
        }
    }
    return result;
}

/**
 * @brief Resolves a local element name from an XML qualified name.
 * @param name Qualified XML element name.
 * @return Name after its prefix or the entire unqualified name.
 */
std::string_view LocalName(std::string_view name) noexcept {
    const auto colon = name.find(':');
    return colon == std::string_view::npos ? name : name.substr(colon + 1);
}

/**
 * @brief Collects stops from the first gradient with any stop children.
 * @param definitions Gradient inheritance chain in precedence order.
 * @return Clamped and ordered stops in straight sRGB.
 */
std::vector<ColorStop> ReadStops(std::span<const XmlNode* const> definitions) {
    std::vector<ColorStop> stops;
    for (const auto* definition : definitions) {
        const auto inherited = StopProperty(*definition, "color", "black");
        for (const auto& child : definition->children_) {
            if (LocalName(child.name_) != "stop") {
                continue;
            }
            const double previous = stops.empty() ? 0.0 : stops.back().offset_;
            const double position = std::clamp(
                ReadSvgLength(child.Attribute("offset").value_or("0"), 1.0), previous, 1.0);
            const auto token = StopProperty(child, "stop-color", "black");
            const auto color = ReadSvgColor(
                token == "currentColor" ? StopProperty(child, "color", inherited) : token);
            const double opacity =
                std::clamp(ReadSvgLength(StopProperty(child, "stop-opacity", "1"), 1.0), 0.0, 1.0);
            const auto alpha =
                static_cast<std::uint32_t>(std::lround(static_cast<double>(color >> 24) * opacity));
            stops.push_back({position, (color & 0x00ffffffu) | (alpha << 24)});
        }
        if (!stops.empty()) {
            break;
        }
    }
    return stops;
}

/**
 * @brief Maps the SVG gradient spread method to native repetition behavior.
 * @param value SVG spreadMethod attribute.
 * @return Native gradient extension.
 */
GradientExtend ReadSpread(std::string_view value) {
    if (value == "pad") {
        return GradientExtend::PAD;
    }
    if (value == "repeat") {
        return GradientExtend::REPEAT;
    }
    if (value == "reflect") {
        return GradientExtend::REFLECT;
    }
    InvalidSvg("SVG gradient spreadMethod is unsupported");
}

/**
 * @brief Builds a constant gradient matching the last stop of a degenerate SVG gradient.
 * @param stop Last stop in document order.
 * @return Constant straight sRGB source.
 */
Gradient LastStop(const ColorStop& stop) {
    return Gradient::Linear(
        {}, {}, std::span(&stop, 1), GradientExtend::PAD, GradientInterpolation::STRAIGHT_SRGB);
}

}

/**
 * @brief Resolves inherited coordinates and compiles one native SVG gradient paint.
 * @param definitions Gradient and its XML fallback definitions.
 * @param radial Whether the source uses moving circles.
 * @param viewport Current user-space dimensions.
 * @param bounds Tight path bounds in local user units.
 * @return Native gradient bound to the draw transform, or no paint.
 */
std::optional<Gradient> ReadSvgGradient(
    std::span<const XmlNode* const> definitions,
    bool                            radial,
    Point                           viewport,
    const std::optional<Rect>&      bounds) {
    /**
     * @brief Resolves the nearest definition of one gradient attribute.
     * @param name Case-sensitive SVG attribute name.
     * @param fallback SVG initial attribute value.
     * @return Borrowed attribute value.
     */
    const auto attribute = [&](std::string_view name, std::string_view fallback) {
        for (const auto* definition : definitions) {
            if (const auto value = definition->Attribute(name)) {
                return TrimSvg(*value);
            }
        }
        return fallback;
    };
    auto       transform = ReadSvgTransform(attribute("gradientTransform", ""));
    const auto units     = attribute("gradientUnits", "objectBoundingBox");
    if (units == "objectBoundingBox") {
        if (!bounds || bounds->width_ == 0.0 || bounds->height_ == 0.0) {
            return std::nullopt;
        }
        transform =
            transform.FollowedBy({bounds->width_, 0, 0, bounds->height_, bounds->x_, bounds->y_});
        viewport = {1, 1};
    } else if (units != "userSpaceOnUse") {
        InvalidSvg("SVG gradientUnits is unsupported");
    }
    if (!transform.Inverse()) {
        return std::nullopt;
    }
    if (attribute("color-interpolation", "sRGB") != "sRGB") {
        InvalidSvg("SVG gradient requires sRGB color interpolation");
    }
    const auto extend = ReadSpread(attribute("spreadMethod", "pad"));
    const auto stops  = ReadStops(definitions);
    if (stops.empty()) {
        return std::nullopt;
    }
    constexpr auto kInterpolation = GradientInterpolation::STRAIGHT_SRGB;
    if (!radial) {
        const Point from = {
            ReadSvgLength(attribute("x1", "0%"), viewport.x_),
            ReadSvgLength(attribute("y1", "0%"), viewport.y_),
        };
        const Point to = {
            ReadSvgLength(attribute("x2", "100%"), viewport.x_),
            ReadSvgLength(attribute("y2", "0%"), viewport.y_),
        };
        if (from.x_ == to.x_ && from.y_ == to.y_) {
            return LastStop(stops.back());
        }
        auto source = Gradient::Linear(from, to, stops, extend, kInterpolation);
        source.SetUserTransform(transform);
        return source;
    }

    const auto  cx     = attribute("cx", "50%");
    const auto  cy     = attribute("cy", "50%");
    const Point center = {ReadSvgLength(cx, viewport.x_), ReadSvgLength(cy, viewport.y_)};
    const Point focus  = {
        ReadSvgLength(attribute("fx", cx), viewport.x_),
        ReadSvgLength(attribute("fy", cy), viewport.y_),
    };
    const double diagonal    = std::hypot(viewport.x_, viewport.y_) / std::numbers::sqrt2_v<double>;
    const double radius      = ReadSvgLength(attribute("r", "50%"), diagonal);
    const double innerRadius = ReadSvgLength(attribute("fr", "0%"), diagonal);
    if (radius < 0.0 || innerRadius < 0.0) {
        InvalidSvg("SVG radial gradient radii must be nonnegative");
    }
    if (radius == 0.0) {
        return LastStop(stops.back());
    }
    if (innerRadius == radius && focus.x_ == center.x_ && focus.y_ == center.y_) {
        return std::nullopt;
    }
    auto source =
        Gradient::Radial(focus, innerRadius, center, radius, stops, extend, kInterpolation);
    source.SetUserTransform(transform);
    return source;
}

}
