/**
 * @file gradient-geometry.h
 * @brief Converts sample coordinates to gradient positions.
 */

#ifndef XOS_PICASSO_GEOMETRY_GRADIENT_GEOMETRY_H
#define XOS_PICASSO_GEOMETRY_GRADIENT_GEOMETRY_H

#include "point.h"

namespace XOS::Picasso::Detail {

/**
 * @brief Projects a point onto a normalized gradient axis.
 * @param sample Point in device units.
 * @param from Start point.
 * @param to End point.
 * @return Unbounded position, or zero for a zero-length axis.
 */
[[nodiscard]] double LinearPosition(Point sample, Point from, Point to) noexcept;

/**
 * @brief Solves for the outermost circle through a sample along the gradient cone.
 * @param sample Point in device units.
 * @param from Start circle center.
 * @param fromRadius Start radius.
 * @param to End circle center.
 * @param toRadius End radius.
 * @return Unbounded position, or NaN when no nonnegative radius intersects.
 */
[[nodiscard]] double
RadialPosition(Point sample, Point from, double fromRadius, Point to, double toRadius) noexcept;

/**
 * @brief Measures clockwise angle in turns from a chosen starting ray.
 * @param sample Point in device units.
 * @param center Angular gradient origin.
 * @param start Angle from the positive x axis, in radians.
 * @return Unbounded position in turns.
 */
[[nodiscard]] double ConicPosition(Point sample, Point center, double start) noexcept;

}

#endif
