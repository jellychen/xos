/**
 * @file shapes.h
 * @brief Converts SVG basic shapes to Picasso paths.
 */

#ifndef XOS_PICASSO_SVG_SHAPES_H
#define XOS_PICASSO_SVG_SHAPES_H

#include "xml-node.h"
#include "../geometry/path.h"

#include <optional>
#include <string_view>

namespace XOS::Picasso::Detail {

/**
 * @brief Reads a length attribute or uses a fallback in user units.
 * @param element Source element.
 * @param name Length attribute name.
 * @param reference Extent for percentages.
 * @param fallback Length used if the attribute is missing.
 * @return Resolved value in user units.
 */
[[nodiscard]] double ReadSvgLength(
    const XmlNode&   element,
    std::string_view name,
    double           reference,
    double           fallback = 0.0);

/**
 * @brief Compiles a path or primitive SVG shape.
 * @param kind Unqualified SVG element name.
 * @param element Source attributes.
 * @param viewport Absolute viewport dimensions in user units.
 * @return Shape geometry or no value for a non-shape element.
 */
[[nodiscard]] std::optional<Path>
ReadSvgShape(std::string_view kind, const XmlNode& element, Point viewport);

}

#endif
