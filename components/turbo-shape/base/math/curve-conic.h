/**
 * @file curve-conic.h
 * @brief Curve conic for geometry primitives.
 */

#ifndef TS_BASE_MATH_CURVE_CONIC_H
#define TS_BASE_MATH_CURVE_CONIC_H

#include "base/require.h"
#include "scalar.h"
#include "vector.h"

namespace XOS::TS::Math {

/**
 * @brief Curve conic for geometry.
 */
class CurveConic {
public:

    /**
     * @brief Initializes the curve conic with its default state.
     */
    CurveConic() = default;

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

    /**
     * @brief Rational weight of the control point.
     */
    float w_;
};

}

#endif
