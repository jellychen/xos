/**
 * @file ray.h
 * @brief Measures rational spline distance to a forward ray.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_CURVE_RAY_H
#define TS_SOLID_CURVE_RAY_H

#include "closest.h"

namespace XOS::TS::Solid {

/**
 * @brief Returns the closest curve sample and its corresponding point on the ray.
 */
struct CurveRayPoint {
    /**
     * @brief Native position, parameter and Euclidean separation.
     */
    CurvePoint curve_;
    /**
     * @brief Nearest point on the closed half-line.
     */
    glm::dvec3 on_ray_;
};

/**
 * @brief Finds the global nearest point on a spline to a forward half-line.
 * @param curve Continuous positive-weight spline.
 * @param origin Finite ray origin.
 * @param direction Nonzero forward vector.
 * @param tolerance Finite positive requested precision in model units.
 * @return Point pair with native curve parameter or no result for invalid data or exhausted work.
 */
[[nodiscard]] std::optional<CurveRayPoint>
ClosestToRay(const Curve& curve, glm::dvec3 origin, glm::dvec3 direction, double tolerance = 1.e-5);

}

#endif
