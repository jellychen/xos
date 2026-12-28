/**
 * @file drawing-angle.h
 * @brief Evaluates reduced drawing angles with reproducible rounding.
 * @details See solid/NOTICE for the Sun msun attribution.
 */

#ifndef TS_SOLID_CURVE_DRAWING_ANGLE_H
#define TS_SOLID_CURVE_DRAWING_ANGLE_H

#include <glm/vec2.hpp>

namespace XOS::TS::Solid::Detail {

/**
 * @brief Restores the original quadrant before the final rounding.
 * @param v Planar direction.
 * @return Principal angle in radians, preserving signed axes.
 */
[[nodiscard]] double DrawingAngle(glm::dvec2 v) noexcept;

/**
 * @brief Evaluates a planar length with split squares in descending magnitude.
 * @param point Finite displacement.
 * @return Euclidean length after exponent rescaling.
 */
[[nodiscard]] double DrawingLength(glm::dvec2 point) noexcept;

/**
 * @brief Evaluates the direction of a signed drawing angle.
 * @param angle Angle in radians, with deterministic reduction through one million radians.
 * @return Cosine and sine, in that order.
 */
glm::dvec2 DrawingDirection(double angle) noexcept;

/**
 * @brief Evaluates the tangent on the standard reduced circular interval.
 * @param radians Angle in radians.
 * @return Signed tangent.
 */
[[nodiscard]] double DrawingTangent(double radians) noexcept;

/**
 * @brief Converts a DXF bulge to its signed circular sweep.
 * @param bulge Signed tangent of the quarter sweep with magnitude at most one.
 * @return Sweep in radians.
 */
[[nodiscard]] double DrawingSweep(double bulge) noexcept;

}

#endif
