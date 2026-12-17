/**
 * @file curve-conic.cc
 * @brief Curve conic for geometry primitives.
 */

#include "curve-conic.h"

namespace XOS::TS::Math3D {

/**
 * @brief Interpolates between the supplied values.
 * @param t Interpolation or ray parameter.
 * @return Computed position in the target coordinate frame.
 */
glm::vec3 CurveConic::Interpolate(float t) const {
    const auto tPow2   = t * t;
    const auto omt     = 1.0f - t;
    const auto omtPow2 = omt * omt;
    const auto s0      = omtPow2 * p0_;
    const auto s1      = 2 * t * omt * w_ * p1_;
    const auto s2      = tPow2 * p2_;
    const auto s3      = omtPow2;
    const auto s4      = 2 * t * omt * w_ + tPow2;
    return (s0 + s1 + s2) / (s3 * s4);
}

}
