/**
 * @file style.cc
 * @brief Computes SVG paint properties from attributes and inline declarations.
 */

#include "style.h"

#include "coordinates.h"
#include "number-list.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>

namespace XOS::Picasso::Detail {
namespace {

/**
 * @brief Reads a unit opacity and clamps to its valid range.
 * @param value Fractional or percentage opacity.
 * @return Opacity between zero and one.
 */
double ReadOpacity(std::string_view value) {
    value              = TrimSvg(value);
    const bool percent = value.ends_with('%');
    if (percent) {
        value.remove_suffix(1);
    }
    NumberList   numbers(value);
    const double result = numbers.Read();
    numbers.RequireEnd();
    return std::clamp(result * (percent ? 0.01 : 1.0), 0.0, 1.0);
}

/**
 * @brief Reads the winding convention used for fills and clips.
 * @param value Presentation property value.
 * @return Native fill rule.
 */
FillRule ReadFillRule(std::string_view value) {
    if (value == "evenodd") {
        return FillRule::EVEN_ODD;
    }
    if (value == "nonzero") {
        return FillRule::WINDING;
    }
    InvalidSvg("SVG fill and clip rules must be nonzero or evenodd");
}

/**
 * @brief Parses the cap property for visible stroke and dash endpoints.
 * @param value Presentation property value.
 * @return Native line cap.
 */
LineCap ReadLineCap(std::string_view value) {
    if (value == "butt") {
        return LineCap::BUTT;
    }
    if (value == "round") {
        return LineCap::ROUND;
    }
    if (value == "square") {
        return LineCap::SQUARE;
    }
    InvalidSvg("SVG stroke-linecap is unsupported");
}

/**
 * @brief Parses the joint format for adjacent stroke segments.
 * @param value Presentation property value.
 * @return Native line join.
 */
LineJoin ReadLineJoin(std::string_view value) {
    if (value == "miter") {
        return LineJoin::MITER;
    }
    if (value == "round") {
        return LineJoin::ROUND;
    }
    if (value == "bevel") {
        return LineJoin::BEVEL;
    }
    InvalidSvg("SVG stroke-linejoin is unsupported");
}

/**
 * @brief Reads a vector dash pattern in user units and discards an all-zero cycle.
 * @param text Source string containing lengths or none.
 * @param reference Percentage reference for a length.
 * @return Dash lengths owned by the new style.
 */
std::vector<double> ReadDashes(std::string_view text, double reference) {
    std::vector<double> dashes;
    if (text == "none") {
        return dashes;
    }
    bool positive = false;
    while (!text.empty()) {
        const auto   boundary = text.find_first_of(" ,\t\r\n");
        const double length   = ReadSvgLength(text.substr(0, boundary), reference);
        if (length < 0.0) {
            InvalidSvg("SVG dash lengths must be nonnegative");
        }
        dashes.push_back(length);
        positive |= length > 0.0;
        if (boundary == std::string_view::npos) {
            break;
        }
        text = TrimSvg(text.substr(boundary));
        if (text.starts_with(',')) {
            text = TrimSvg(text.substr(1));
            if (text.empty()) {
                InvalidSvg("SVG dash array contains a trailing comma");
            }
        }
    }
    if (!positive) {
        dashes.clear();
    }
    return dashes;
}

/**
 * @brief Represents one presentation property's cascade on a single element.
 */
struct Declaration {
    /**
     * @brief Value borrowed from an inline declaration or presentation attribute.
     */
    std::string_view value_;

    /**
     * @brief Whether an inline declaration used the important priority.
     */
    bool important_ = false;
};

/**
 * @brief Applies presentation attributes and inline declarations in cascade order.
 * @param element XML element with presentation attributes.
 * @param properties Supported property names in evaluation order.
 * @param declarations Corresponding cascade result slots.
 */
void CollectDeclarations(
    const XmlNode&                    element,
    std::span<const std::string_view> properties,
    std::span<Declaration>            declarations) {
    for (std::size_t i = 0; i < properties.size(); ++i) {
        if (const auto value = element.Attribute(properties[i])) {
            declarations[i].value_ = TrimSvg(*value);
        }
    }
    auto remaining = element.Attribute("style").value_or("");
    while (!remaining.empty()) {
        const auto delimiter   = remaining.find(';');
        const auto declaration = TrimSvg(remaining.substr(0, delimiter));
        remaining              = delimiter == std::string_view::npos ? std::string_view{}
                                                                     : remaining.substr(delimiter + 1);
        if (declaration.empty()) {
            continue;
        }
        const auto colon = declaration.find(':');
        if (colon == std::string_view::npos) {
            InvalidSvg("SVG inline style contains a malformed declaration");
        }
        const auto name     = TrimSvg(declaration.substr(0, colon));
        auto       value    = TrimSvg(declaration.substr(colon + 1));
        const auto property = std::ranges::find(properties, name);
        if (property == properties.end()) {
            InvalidSvg("SVG inline style contains an unsupported property");
        }
        constexpr std::string_view kImportant = "!important";
        const bool                 important  = value.ends_with(kImportant);
        if (important) {
            value = TrimSvg(value.substr(0, value.size() - kImportant.size()));
        }
        const auto index = static_cast<std::size_t>(property - properties.begin());
        if (important || !declarations[index].important_) {
            declarations[index] = {value, important};
        }
    }
}

/**
 * @brief Checks whether an effect attribute uses its inactive value.
 * @param value Declared property value.
 */
void RequireInactive(std::string_view value) {
    if (value != "none") {
        InvalidSvg("SVG mask, filter, marker or vector effect is unsupported");
    }
}

}

/**
 * @brief Computes inheriting paint properties and local effects for a node.
 * @param element XML source for this element.
 * @param parent Previously computed parent properties.
 * @param viewport Current user-space width and height.
 * @return Resolved style.
 */
SvgStyle ReadSvgStyle(const XmlNode& element, const SvgStyle& parent, Point viewport) {
    using namespace std::literals;
    constexpr std::array kProperties = {
        "color"sv,
        "fill"sv,
        "stroke"sv,
        "fill-opacity"sv,
        "stroke-opacity"sv,
        "opacity"sv,
        "fill-rule"sv,
        "clip-rule"sv,
        "stroke-width"sv,
        "stroke-miterlimit"sv,
        "stroke-linecap"sv,
        "stroke-linejoin"sv,
        "stroke-dasharray"sv,
        "stroke-dashoffset"sv,
        "display"sv,
        "visibility"sv,
        "shape-rendering"sv,
        "clip-path"sv,
        "mask"sv,
        "filter"sv,
        "marker-start"sv,
        "marker-mid"sv,
        "marker-end"sv,
        "marker"sv,
        "vector-effect"sv,
    };
    std::array<Declaration, kProperties.size()> declarations;
    CollectDeclarations(element, kProperties, declarations);
    SvgStyle style        = parent;
    style.opacity_        = 1.0;
    style.displayed_      = true;
    style.clip_           = {};
    const double diagonal = std::hypot(viewport.x_, viewport.y_) / std::numbers::sqrt2_v<double>;
    for (std::size_t i = 0; i < kProperties.size(); ++i) {
        const auto name  = kProperties[i];
        const auto value = declarations[i].value_;
        if (value.empty()) {
            continue;
        }
        if (value == "inherit") {
            if (name == "opacity") {
                style.opacity_ = parent.opacity_;
            } else if (name == "clip-path") {
                style.clip_ = parent.clip_;
            }
            continue;
        }
        if (name == "color") {
            style.color_ = value == "currentColor" ? parent.color_ : ReadSvgColor(value);
        } else if (name == "fill") {
            style.fill_ = value;
        } else if (name == "stroke") {
            style.stroke_ = value;
        } else if (name == "fill-opacity") {
            style.fill_opacity_ = ReadOpacity(value);
        } else if (name == "stroke-opacity") {
            style.stroke_opacity_ = ReadOpacity(value);
        } else if (name == "opacity") {
            style.opacity_ = ReadOpacity(value);
        } else if (name == "fill-rule") {
            style.fill_rule_ = ReadFillRule(value);
        } else if (name == "clip-rule") {
            style.clip_rule_ = ReadFillRule(value);
        } else if (name == "stroke-width") {
            style.line_.width_ = ReadSvgLength(value, diagonal);
            if (style.line_.width_ < 0.0) {
                InvalidSvg("SVG stroke width must be nonnegative");
            }
        } else if (name == "stroke-miterlimit") {
            NumberList number(value);
            style.line_.miter_limit_ = number.Read();
            number.RequireEnd();
            if (style.line_.miter_limit_ < 1.0) {
                InvalidSvg("SVG stroke miter limit must be at least one");
            }
        } else if (name == "stroke-linecap") {
            style.line_.cap_ = ReadLineCap(value);
        } else if (name == "stroke-linejoin") {
            style.line_.join_ = ReadLineJoin(value);
        } else if (name == "stroke-dasharray") {
            style.dashes_ = ReadDashes(value, diagonal);
        } else if (name == "stroke-dashoffset") {
            style.line_.dash_offset_ = ReadSvgLength(value, diagonal);
        } else if (name == "display") {
            style.displayed_ = value != "none";
        } else if (name == "visibility") {
            style.visible_ = value == "visible";
        } else if (name == "shape-rendering") {
            style.antialias_ = value != "crispEdges";
        } else if (name == "clip-path") {
            style.clip_ = value == "none" ? std::string_view{} : value;
        } else {
            RequireInactive(value);
        }
    }
    return style;
}

/**
 * @brief Quantizes unit opacity for use by a Paint.
 * @param opacity Opacity after SVG clamping.
 * @return Nearest coverage byte.
 */
std::uint8_t SvgOpacityByte(double opacity) noexcept {
    return static_cast<std::uint8_t>(std::lround(opacity * 255.0));
}

/**
 * @brief Builds the native paint for one solid fill or stroke.
 * @param paint Output native configuration.
 * @param source CSS color token.
 * @param style Computed SVG settings for the draw.
 * @param stroke Whether this draw paints the path outline.
 */
void ConfigureSvgSolidPaint(
    Paint&           paint,
    std::string_view source,
    const SvgStyle&  style,
    bool             stroke) {
    const auto color = source == "currentColor" ? style.color_ : ReadSvgColor(source);
    paint.SetColor(
        static_cast<std::uint8_t>(color >> 16),
        static_cast<std::uint8_t>(color >> 8),
        static_cast<std::uint8_t>(color),
        static_cast<std::uint8_t>(color >> 24));
    ConfigureSvgPaint(paint, style, stroke);
}

/**
 * @brief Applies common SVG coverage, stroke and winding properties to a native paint.
 * @param paint Native configuration for one paint source.
 * @param style Computed SVG element properties.
 * @param stroke Whether the paint will render a path outline.
 */
void ConfigureSvgPaint(Paint& paint, const SvgStyle& style, bool stroke) {
    paint.SetAntialias(style.antialias_);
    paint.SetOpacity(SvgOpacityByte(stroke ? style.stroke_opacity_ : style.fill_opacity_));
    if (stroke) {
        auto line    = style.line_;
        line.dashes_ = style.dashes_;
        paint.SetStyle(PaintStyle::STROKE);
        paint.SetStrokeStyle(line);
    } else {
        paint.SetFillRule(style.fill_rule_);
    }
}

}
