/**
 * @file style.h
 * @brief Resolves SVG presentation properties into native paint settings.
 */

#ifndef XOS_PICASSO_SVG_STYLE_H
#define XOS_PICASSO_SVG_STYLE_H

#include "xml-node.h"
#include "../core/paint.h"

#include <cstdint>
#include <string_view>
#include <vector>

namespace XOS::Picasso::Detail {

/**
 * @brief Computed SVG presentation properties for one element.
 * @details Color tokens borrow from the XML document while the render tree is compiled.
 */
struct SvgStyle {
    /**
     * @brief Fill color or the SVG paint keywords none and currentColor.
     */
    std::string_view fill_ = "black";

    /**
     * @brief Stroke color or the SVG paint keywords none and currentColor.
     */
    std::string_view stroke_ = "none";

    /**
     * @brief Computed color in straight 0xAARRGGBB for any currentColor references.
     */
    std::uint32_t color_ = 0xff000000u;

    /**
     * @brief Opacity multiplier for the fill operation.
     */
    double fill_opacity_ = 1.0;

    /**
     * @brief Opacity multiplier for the stroke operation.
     */
    double stroke_opacity_ = 1.0;

    /**
     * @brief Opacity of this element after its child draws have been composed.
     */
    double opacity_ = 1.0;

    /**
     * @brief Winding rule of the fill component.
     */
    FillRule fill_rule_ = FillRule::WINDING;

    /**
     * @brief Winding rule if this element is used as clipping geometry.
     */
    FillRule clip_rule_ = FillRule::WINDING;

    /**
     * @brief Stroke width, joints, caps, and dash phase.
     */
    StrokeStyle line_;

    /**
     * @brief Owned dash lengths, attached to the native stroke style when building a paint.
     */
    std::vector<double> dashes_;

    /**
     * @brief Whether the element and its descendants are suppressed by display.
     */
    bool displayed_ = true;

    /**
     * @brief Whether this element draws its own shape.
     */
    bool visible_ = true;

    /**
     * @brief Whether path edges use gray coverage.
     */
    bool antialias_ = true;

    /**
     * @brief Local clip-path reference, or an empty string.
     */
    std::string_view clip_;
};

/**
 * @brief Computes presentation attributes and inline styles given the inherited values.
 * @param element XML element.
 * @param parent Inherited style in the parent.
 * @param viewport Coordinate extents in local units, for percentages.
 * @return New element style. It borrows color and clip tokens from XML attributes.
 */
[[nodiscard]] SvgStyle ReadSvgStyle(const XmlNode& element, const SvgStyle& parent, Point viewport);

/**
 * @brief Applies paint settings shared between solid colors and gradient sources.
 * @param paint Native configuration to complete.
 * @param style Computed element properties.
 * @param stroke Whether the output is a stroke paint.
 */
void ConfigureSvgPaint(Paint& paint, const SvgStyle& style, bool stroke);

/**
 * @brief Converts a resolved SVG opacity into a byte.
 * @param opacity Unit opacity.
 * @return Nearest representable coverage value.
 */
[[nodiscard]] std::uint8_t SvgOpacityByte(double opacity) noexcept;

/**
 * @brief Converts an SVG solid paint token into a native paint.
 * @param paint Native configuration to complete.
 * @param source Color token or currentColor.
 * @param style Computed element properties.
 * @param stroke Whether this paint configures the stroke.
 */
void ConfigureSvgSolidPaint(
    Paint&           paint,
    std::string_view source,
    const SvgStyle&  style,
    bool             stroke);

/**
 * @brief Parses one CSS color supported by the SVG front end.
 * @param value CSS paint color token.
 * @return Straight 0xAARRGGBB.
 */
[[nodiscard]] std::uint32_t ReadSvgColor(std::string_view value);

}

#endif
