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

namespace XOS::TS::Solid {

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
