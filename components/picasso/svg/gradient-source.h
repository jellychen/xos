/**
 * @file gradient-source.h
 * @brief Compiles SVG linear and radial paint server definitions.
 */

#ifndef XOS_PICASSO_SVG_GRADIENT_SOURCE_H
#define XOS_PICASSO_SVG_GRADIENT_SOURCE_H

#include "xml-node.h"
#include "../core/gradient.h"
#include "../geometry/rect.h"

#include <optional>
#include <span>

namespace XOS::Picasso::Detail {

/**
 * @brief Creates a local-coordinate gradient from ordered primary and fallback definitions.
 * @param definitions Paint server followed by the definitions in its href chain.
 * @param radial Whether the primary definition is radial.
 * @param viewport Current SVG user coordinate dimensions, for percentages.
 * @param bounds Tight local bounds of the painted object.
 * @return Gradient, or no value when SVG disables a bounding-box or stopless paint.
 */
[[nodiscard]] std::optional<Gradient> ReadSvgGradient(
    std::span<const XmlNode* const> definitions,
    bool                            radial,
    Point                           viewport,
    const std::optional<Rect>&      bounds);

}

#endif
