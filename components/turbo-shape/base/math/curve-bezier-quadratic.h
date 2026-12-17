/**
 * @file curve-bezier-quadratic.h
 * @brief Curve bezier quadratic for geometry primitives.
 */

#ifndef TS_BASE_MATH_CURVE_BEZIER_QUADRATIC_H
#define TS_BASE_MATH_CURVE_BEZIER_QUADRATIC_H

#include "base/require.h"
#include "scalar.h"
#include "vector.h"

namespace XOS::TS::Math {

/**
 * @brief Curve bezier quadratic for geometry.
 */
class CurveBezierQuadratic {
public:

    /**
     * @brief Initializes the curve bezier quadratic with its default state.
     */
    CurveBezierQuadratic() = default;

    /**
     * @brief Interpolates between the supplied values.
     * @param t Interpolation or ray parameter.
     * @return Computed position in the target coordinate frame.
     */
    glm::vec2 Interpolate(float t = 0) const;

    /**
     * @brief Start point.
     */
    glm::vec2 p0_;

    /**
     * @brief Control point.
     */
    glm::vec2 p1_;

    /**
     * @brief End point.
     */
    glm::vec2 p2_;
};

}

#endif
