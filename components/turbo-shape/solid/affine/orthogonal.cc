/**
 * @file orthogonal.cc
 * @brief Builds sketch axes with the same frame as circular edges and trims.
 * @details Adapted from USD BRep SmVector3d. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "orthogonal.h"

#include "axes.h"
#include "solid/nurbs/homogeneous.h"

#include <algorithm>
#include <cmath>

#include <glm/geometric.hpp>

namespace XOS::TS::Solid {
namespace Detail {

/**
 * @brief Applies the reference squared threshold before componentwise division.
 * @param v Input vector replaced by its direction or positive Z for a near-zero input.
 * @return False for a singular or nonfinite vector.
 */
bool Unitize(glm::dvec3& v) noexcept {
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
bool OrthogonalFrame(glm::dvec3& x, glm::dvec3& y, glm::dvec3& z) noexcept {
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

/**
 * @brief Finds orthonormal sketch axes from a direction and a preferred side.
 * @param x Primary direction.
 * @param y Preferred secondary direction, possibly zero.
 * @return Orthonormal axes or no value for a missing first direction or nonfinite input.
 */
std::optional<PlaneAxes> OrthonormalAxes(glm::dvec3 x, glm::dvec3 y) noexcept {
    if (!Detail::Finite(x) || !Detail::Finite(y)) {
        return {};
    }

    // Keep the public API usable when a finite vector's squared length overflows.
    for (auto* axis : {&x, &y}) {
        if (std::isinf(glm::dot(*axis, *axis))) {
            *axis /= std::max({std::abs(axis->x), std::abs(axis->y), std::abs(axis->z)});
        }
    }

    glm::dvec3 normal;
    if (!Detail::OrthogonalFrame(x, y, normal)) {
        return {};
    }
    return PlaneAxes{x, y};
}

}
