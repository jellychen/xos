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
 * @brief Estimates subdivision storage from the control polygon's second differences.
 * @param commands Commands beginning with the first segment of a contour.
 * @param from Initial point of the contour.
 * @param tolerance Maximum control deviation in device units.
 * @return Bounded reservation hint including the initial point.
 */
[[nodiscard]] std::size_t
EstimateContourPoints(std::span<const PathCommand> commands, Point from, double tolerance) noexcept;

/**
 * @brief Converts absolute paths to polylines while keeping explicit contour closures.
 * @param path Path geometry in user units.
 * @param tolerance Bound on cubic control deviation in user units, at least 1/65536.
 * @return Polylines in traversal order.
 * @throws std::invalid_argument If tolerance is nonfinite or outside the supported range.
 * @throws std::length_error If a curve exceeds the subdivision limit.
 */
[[nodiscard]] std::vector<Contour> FlattenPath(const Path& path, double tolerance);

/**
 * @brief Replaces contours in reusable storage while retaining their vertex capacity.
 * @param path Absolute path geometry.
 * @param tolerance Maximum control deviation in path units.
 * @param contours Previous contents are replaced, including closure flags.
 * @param fixedCubics Whether the caller verified grid-aligned control points for fixed subdivision.
 */
void FlattenPath(
    const Path&           path,
    double                tolerance,
    std::vector<Contour>& contours,
    bool                  fixedCubics = false);

}

#endif
