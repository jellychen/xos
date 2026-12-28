/**
 * @file plane-boundary.h
 * @brief Computes the bounded analytic isocurves used by a rectangular support.
 * @details Adapted from NVIDIA SMLib. See solid/NOTICE.
 */

#ifndef TS_SOLID_HELD_PLANE_BOUNDARY_H
#define TS_SOLID_HELD_PLANE_BOUNDARY_H

#include "solid/affine/orthogonal.h"

#include <array>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid::Detail {

/**
 * @brief Builds the four corners in upward traversal order, starting at minimum U and V.
 * @param a Minimum U and V.
 * @param b Maximum U and minimum V.
 * @param c Maximum U and V.
 * @param d Minimum U and maximum V.
 * @return Topological corners after constructing the directed bounded lines.
 */
[[nodiscard]] inline std::array<glm::dvec3, 4>
PlaneBoundary(glm::dvec3 a, glm::dvec3 b, glm::dvec3 c, glm::dvec3 d) noexcept {
    /*
     * SmLine normalizes the supplied unit direction again after storing the original scale.
     */
    const auto end = [](glm::dvec3 from, glm::dvec3 to) {
        auto       vector = to - from;
        const auto scale  = glm::length(vector);
        if (!Unitize(vector)) {
            return from;
        }
        return from + scale * (vector / glm::length(vector));
    };
    return {a, end(a, b), end(b, c), end(a, d)};
}

}

#endif
