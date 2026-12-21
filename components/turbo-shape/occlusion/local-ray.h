/**
 * @file local-ray.h
 * @brief Invariant ray coefficients shared by all visited nodes and triangles.
 */

#ifndef TS_OCCLUSION_LOCAL_RAY_H
#define TS_OCCLUSION_LOCAL_RAY_H

#include <algorithm>
#include <cmath>
#include <limits>

#include <glm/vec3.hpp>

namespace XOS::TS::Detail {

/**
 * @brief Construct once for a finite nonzero model-space direction, without normalizing it.
 */
struct LocalRay {
    /**
     * @brief Ray origin in model units before rounding for vectorized slab tests.
     */
    glm::dvec3 origin_;

    /**
     * @brief Local displacement per world distance unit or per visibility segment.
     */
    glm::dvec3 direction_;

    /**
     * @brief Single-precision model-space origin for the four sibling boxes.
     */
    glm::vec3 base_;

    /**
     * @brief Signed reciprocals of direction components, zero for a parallel slab.
     */
    glm::vec3 inverse_;

    /**
     * @brief Absolute ray-parameter shift due to rounding the origin on each axis.
     */
    glm::vec3 error_;

    /**
     * @brief Axis of greatest absolute local displacement, used as the depth divisor.
     */
    int z_;

    /**
     * @brief First transverse model axis in the projection onto the ray plane.
     */
    int x_;

    /**
     * @brief Remaining transverse model axis, completing a cyclic permutation.
     */
    int y_;

    /**
     * @brief Ratio of first transverse displacement to dominant displacement.
     */
    double shear_x_;

    /**
     * @brief Ratio of second transverse displacement to dominant displacement.
     */
    double shear_y_;

    /**
     * @brief Reciprocal dominant displacement converting projected depth to ray parameter.
     */
    double scale_z_;

    /**
     * @brief Use full precision for ranges that float slabs cannot safely represent.
     */
    bool wide_ = false;

    /**
     * @brief Selects a stable projection and amortizes divisions over the traversal.
     * @param origin Local eye or ray source.
     * @param direction Nonzero local displacement per unit ray parameter.
     */
    LocalRay(const glm::dvec3& origin, const glm::dvec3& direction) noexcept
        : origin_(origin), direction_(direction), base_(origin) {
        /*
         * A dominant divisor bounds both shear coefficients by one. The two
         * transverse axes may retain either handedness for a two-sided test.
         */
        z_ = std::abs(direction.x) >= std::abs(direction.y) ? 0 : 1;
        if (std::abs(direction.z) > std::abs(direction[z_])) {
            z_ = 2;
        }
        x_       = (z_ + 1) % 3;
        y_       = (z_ + 2) % 3;
        scale_z_ = 1.0 / direction[z_];
        shear_x_ = direction[x_] * scale_z_;
        shear_y_ = direction[y_] * scale_z_;

        /*
         * Rounding the origin after an instance transform shifts both slab distances.
         * Account for that shift separately from relative multiplication error.
         */
        for (int axis = 0; axis < 3; ++axis) {
            const double inverse = direction[axis] == 0 ? 0 : 1.0 / direction[axis];
            inverse_[axis]       = static_cast<float>(inverse);
            error_[axis] = static_cast<float>(std::abs((origin[axis] - base_[axis]) * inverse));
            wide_ |= !std::isfinite(base_[axis]) || !std::isfinite(error_[axis]) ||
                     (inverse != 0 && !std::isnormal(inverse_[axis]));
        }
    }
};

}

#endif
