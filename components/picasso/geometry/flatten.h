/**
 * @file flatten.h
 * @brief Adaptive approximation of path curves.
 */

#ifndef XOS_PICASSO_GEOMETRY_FLATTEN_H
#define XOS_PICASSO_GEOMETRY_FLATTEN_H

#include "contour.h"
#include "path.h"

namespace XOS::Picasso::Detail {

/**
 * @brief Converts absolute paths to polylines while keeping explicit contour closures.
 * @param path Path geometry in user units.
 * @param tolerance Bound on cubic control deviation in user units, at least 1/65536.
 * @return Polylines in traversal order.
 * @throws std::invalid_argument If tolerance is nonfinite or outside the supported range.
 * @throws std::length_error If a curve exceeds the subdivision limit.
 */
[[nodiscard]] std::vector<Contour> FlattenPath(const Path& path, double tolerance);

}

#endif
