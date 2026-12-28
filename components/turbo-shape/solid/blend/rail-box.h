/**
 * @file rail-box.h
 * @brief Computes the cylinder guides for two unequal fillets at a box corner.
 * @details Adapted from NVIDIA USD BRep SmFilletSolver. See solid/NOTICE.
 */

#ifndef TS_SOLID_BLEND_RAIL_BOX_H
#define TS_SOLID_BLEND_RAIL_BOX_H

#include <array>
#include <optional>

#include <glm/vec3.hpp>

namespace XOS::TS::Solid::Detail {

/**
 * @brief Stores each guide in increasing order along the picked edge.
 */
struct RailBox {
    /**
     * @brief Rolling centers followed by the contacts on the first and second supports.
     */
    std::array<glm::dvec3, 2> centers_, first_, second_;

    /**
     * @brief Solves the two end sections in the native box charts, preserving pick order.
     * @param size Positive dimensions of the axis-aligned stock starting at the origin.
     * @param picks Exact midpoints of two complete edges that meet at one corner.
     * @param radii Distinct positive radii below the shortest stock dimension.
     * @return Guides in pick order, absent for incompatible inputs or failed projection.
     */
    [[nodiscard]] static std::optional<std::array<RailBox, 2>> Solve(
        glm::dvec3                       size,
        const std::array<glm::dvec3, 2>& picks,
        const std::array<double, 2>&     radii) noexcept;
};

}

#endif
