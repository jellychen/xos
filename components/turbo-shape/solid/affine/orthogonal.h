/**
 * @file orthogonal.h
 * @brief Normalizes directions and constructs right-handed orthogonal frames.
 * @details Adapted from USD BRep SmVector3d. See solid/NOTICE.
 */

#ifndef TS_SOLID_AFFINE_ORTHOGONAL_H
#define TS_SOLID_AFFINE_ORTHOGONAL_H

#include <cmath>
#include <glm/geometric.hpp>
#include <glm/vec3.hpp>

namespace XOS::TS::Solid::Detail {

/**
 * @brief Applies the reference squared threshold before componentwise division.
 * @param v Input vector replaced by its direction or positive Z for a near-zero input.
 * @return False for a singular or nonfinite vector.
 */
[[nodiscard]] inline bool Unitize(glm::dvec3& v) noexcept {
    const double square = glm::dot(v, v);
    if (square < 1.e-24) {
        v = {0., 0., 1.};
        return false;
    }
    if (!std::isfinite(square)) {
        return false;
    }
    if (std::abs(square - 1.) > 1.e-24) {
        v /= std::sqrt(square);
    }
    return true;
}

/**
 * @brief Builds a right-handed frame with the reference fallback axes.
 * @param x Desired first direction, normalized on success.
 * @param y Preferred second direction, orthogonalized on success.
 * @param z Resulting oriented normal.
 * @return True when all directions are usable.
 */
[[nodiscard]] inline bool OrthogonalFrame(glm::dvec3& x, glm::dvec3& y, glm::dvec3& z) noexcept {
    if (!Unitize(x)) {
        return false;
    }
    z = glm::cross(x, y);
    if (glm::dot(z, z) <= 1.e-24) {
        z = glm::cross(x, glm::dvec3(0., 1., 0.));
        if (glm::dot(z, z) < 1.e-24) {
            z = glm::cross(x, glm::dvec3(0., 0., 1.));
        }
    }
    if (!Unitize(z)) {
        return false;
    }
    y = glm::cross(z, x);
    return Unitize(y);
}

}

#endif
