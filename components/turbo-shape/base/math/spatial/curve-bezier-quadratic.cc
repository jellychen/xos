/**
 * @file curve-bezier-quadratic.cc
 * @brief Curve bezier quadratic for geometry primitives.
 */

#include "curve-bezier-quadratic.h"

namespace XOS::TS::Math3D {

/**
 * @brief Interpolates between the supplied values.
 * @param t Interpolation or ray parameter.
 * @return Computed position in the target coordinate frame.
 */
glm::vec3 CurveBezierQuadratic::Interpolate(float t) const {
    const auto tPow2   = t * t;
    const auto omt     = 1.0f - t;
    const auto omtPow2 = omt * omt;
    return omtPow2 * p0_ + 2 * t * omt * p1_ + tPow2 * p2_;
}

}
