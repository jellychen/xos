/**
 * @file path-bounds.h
 * @brief Tight continuous bounds of drawn path segments.
 */

#ifndef XOS_PICASSO_GEOMETRY_PATH_BOUNDS_H
#define XOS_PICASSO_GEOMETRY_PATH_BOUNDS_H

#include "path.h"
#include "rect.h"

#include <optional>

namespace XOS::Picasso::Detail {

/**
 * @brief Bounds path edges by evaluating Bézier extrema without flattening.
 * @param path Native path in user coordinates.
 * @return Tight rectangle, or no value when the path has no drawn edges.
 */
[[nodiscard]] std::optional<Rect> PathBounds(const Path& path) noexcept;

}

#endif
