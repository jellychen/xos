/**
 * @file outline-math.h
 * @brief Shares directed outline evaluations.
 * @details C++20 adaptation of SolidCore outline operations. See solid/NOTICE.
 */

#ifndef TS_SOLID_SKETCH_OUTLINE_MATH_H
#define TS_SOLID_SKETCH_OUTLINE_MATH_H

#include "outline.h"

namespace XOS::TS::Solid::Outline {

namespace Detail {

/**
 * @brief Returns the direction of a vector with compensated angular reduction.
 * @param v Planar direction.
 * @return Principal angle in radians.
 */
double Direction(glm::dvec2 v) noexcept;

/**
 * @brief Signed area of two planar displacements.
 * @param a First displacement.
 * @param b Second displacement.
 * @return Oriented determinant without contraction.
 */
inline double Determinant(glm::dvec2 a, glm::dvec2 b) noexcept {
    return a.x * b.y - a.y * b.x;
}

/**
 * @brief Measures the positive arc angle modulo one turn.
 * @param arc Directed endpoints and center.
 * @return Counterclockwise sweep in radians.
 */
double Sweep(const Arc& arc) noexcept;

/**
 * @brief Evaluates a conic using the outline weight and denominator floors.
 * @param g Quadratic span.
 * @param t Unit interval parameter.
 * @return Point at the given parameter.
 */
glm::dvec2 Sample(const ProjectedConic& g, double t) noexcept;

}
}

#endif
