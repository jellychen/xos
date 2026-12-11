/**
 * @file curve-clip.h
 * @brief Curve-preserving clipping for a convex path and an axis-aligned rectangle.
 */

#ifndef XOS_PICASSO_GEOMETRY_CURVE_CLIP_H
#define XOS_PICASSO_GEOMETRY_CURVE_CLIP_H

#include "path.h"
#include "trapezoid.h"

#include <optional>

namespace XOS::Picasso::Detail {

/**
 * @brief Intersects a simple convex control polygon's path with a rectangle.
 * @param source Original path, with implicit closure allowed.
 * @param rectangle Exact rectangular edges in path units.
 * @return Closed result retaining cubic pieces, or no value when general clipping is needed.
 */
[[nodiscard]] std::optional<Path> ClipConvexCurve(const Path& source, const Trapezoid& rectangle);

}

#endif
