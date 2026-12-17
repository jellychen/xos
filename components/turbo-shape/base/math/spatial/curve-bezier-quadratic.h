/**
 * @file curve-bezier-quadratic.h
 * @brief Curve bezier quadratic for geometry primitives.
 */

#ifndef TS_BASE_MATH_SPATIAL_CURVE_BEZIER_QUADRATIC_H
#define TS_BASE_MATH_SPATIAL_CURVE_BEZIER_QUADRATIC_H

#include "base/require.h"
#include "base/math/scalar.h"
#include "base/math/vector.h"

namespace XOS::TS::Math3D {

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
    glm::vec3 Interpolate(float t = 0) const;

    /**
     * @brief Start point.
     */
    glm::vec3 p0_;

    /**
     * @brief Control point.
     */
    glm::vec3 p1_;

    /**
     * @brief End point.
     */
    glm::vec3 p2_;
};

}

#endif
