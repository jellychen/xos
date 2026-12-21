/**
 * @file jet.h
 * @brief Describes the local second-order geometry of a parameterized surface.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_SURFACE_JET_H
#define TS_SOLID_SURFACE_JET_H

#include <array>
#include <optional>

#include <glm/vec3.hpp>

namespace XOS::TS::Solid {

/**
 * @brief Cartesian derivatives indexed by U then V, through total order four.
 */
using SurfacePartials = std::array<std::array<glm::dvec3, 5>, 5>;

/**
 * @brief A position and its first and second partials in native parameter units.
 */
struct SurfaceJet {
    /**
     * @brief World position, tangents, then the three independent second derivatives.
     */
    glm::dvec3 point_{}, du_{}, dv_{}, duu_{}, duv_{}, dvv_{};

    /**
     * @brief Computes the oriented unit normal without crossing a pole.
     * @return Normal in U cross V orientation, absent for singular tangents.
     */
    [[nodiscard]] std::optional<glm::dvec3> Normal() const noexcept;

    /**
     * @brief Applies the second fundamental form to world tangent directions.
     * @param a First direction, unit length for normal curvature.
     * @param b Second direction, equal to a for normal curvature.
     * @return Signed curvature contribution or no value at an ill-conditioned metric.
     */
    [[nodiscard]] std::optional<double> Curvature(const glm::dvec3& a, const glm::dvec3& b)
        const noexcept;
};

}

#endif
