/**
 * @file monotone-intersection.h
 * @brief Linear sweep for intersecting two contours with monotone sides.
 */

#ifndef XOS_PICASSO_GEOMETRY_MONOTONE_INTERSECTION_H
#define XOS_PICASSO_GEOMETRY_MONOTONE_INTERSECTION_H

#include "contour.h"
#include "fill-rule.h"
#include "trapezoid.h"

#include <optional>
#include <span>
#include <utility>

namespace XOS::Picasso::Detail {

/**
 * @brief Indices of the lowest and highest y on a validated pair of monotone chains.
 */
using MonotoneRange = std::pair<std::size_t, std::size_t>;

/**
 * @brief Validates both sides before the contour can enter the ordered intersection sweep.
 * @param points Closed contour with optional repeated endpoint.
 * @return Lowest and highest vertex indices, or no value for a more complex contour.
 */
[[nodiscard]] std::optional<MonotoneRange> FindMonotoneRange(
    std::span<const Point> points) noexcept;

/**
 * @brief Tessellates two ascending sides of one closed contour without building an edge list.
 * @param points Flattened vertices in boundary order.
 * @param range Validated extrema of the contour.
 * @param spans Empty reusable output, left empty when the sides cross.
 * @return True when the sweep completed without an interior crossing.
 */
[[nodiscard]] bool TessellateMonotone(
    std::span<const Point>  points,
    MonotoneRange           range,
    std::vector<Trapezoid>& spans);

/**
 * @brief Merge four ordered sides when one monotone contour encloses the other.
 * @param contours Two implicitly closed contours in either order.
 * @param rule Winding or parity test for the enclosed interval.
 * @param spans Empty destination, cleared if the general sweep is required.
 * @return True when every band has a certified boundary order.
 * @throws std::bad_alloc On output storage growth.
 */
[[nodiscard]] bool
TessellateNested(std::span<const Contour> contours, FillRule rule, std::vector<Trapezoid>& spans);

/**
 * @brief Intersects two flattened contours when each scanline has at most two crossings per
 * contour.
 * @param a First implicitly closed polyline.
 * @param b Second implicitly closed polyline.
 * @param first Validated extent of the first contour.
 * @param second Validated extent of the second contour.
 * @return Sorted interior trapezoids.
 */
[[nodiscard]] std::vector<Trapezoid> IntersectMonotone(
    std::span<const Point> a,
    std::span<const Point> b,
    MonotoneRange          first,
    MonotoneRange          second);

}

#endif
