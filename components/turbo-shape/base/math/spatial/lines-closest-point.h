/**
 * @file lines-closest-point.h
 * @brief Lines closest point for geometry primitives.
 */

#ifndef TS_BASE_MATH_SPATIAL_LINES_CLOSEST_POINT_H
#define TS_BASE_MATH_SPATIAL_LINES_CLOSEST_POINT_H

#include "base/require.h"
#include "base/math/vector.h"

namespace XOS::TS::Math3D {

/**
 * @brief Lines closest point for geometry.
 */
class LinesClosestPoint final {
public:

    /**
     * @brief Computes the calc result for geometry.
     * @param l1 Vec3 used for this operation.
     * @param l2 Vec3 used for this operation.
     * @param l1Point L1 point or null when omitted.
     * @param l2Point L2 point or null when omitted.
     * @return Computed vec3.
     */
    static glm::vec3 Calc(
        const glm::vec3 l1[2],
        const glm::vec3 l2[2],
        glm::vec3*      l1Point = nullptr,
        glm::vec3*      l2Point = nullptr);

    /**
     * @brief Projects a model-space point onto the target geometry.
     * @param l1 Vec3 used for this operation.
     * @param l2 Vec3 used for this operation.
     * @return Projected point in the target coordinate frame.
     */
    static glm::vec3 Project(const glm::vec3 l1[2], const glm::vec3 l2[2]);
};

}

#endif
