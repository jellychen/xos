/**
 * @file drop-jet.h
 * @brief Describes one endpoint of a projected UV interval.
 */

#ifndef TS_SOLID_QUERY_DROP_JET_H
#define TS_SOLID_QUERY_DROP_JET_H

#include "solid/surface/jet.h"

#include <array>
#include <optional>
#include <glm/vec2.hpp>

namespace XOS::TS::Solid::Detail {

/**
 * @brief Position and one-sided derivative in the original spatial parameter.
 */
struct DropJet {
    /**
     * @brief Spatial curve parameter.
     */
    double parameter_{};

    /**
     * @brief Native UV coordinates and their rate of change along the curve.
     */
    glm::dvec2 point_{}, derivative_{};

    /**
     * @brief Selects the lower knot intervals for a projected span start.
     * @param upper Tangents evaluated on the upper intervals.
     * @param tangent Forward spatial derivative.
     * @param carried Whether this start was copied from an accepted endpoint.
     * @return Lower-side flags for U and V, absent for nonfinite input.
     */
    [[nodiscard]] static std::optional<glm::bvec2>
    LowerSide(const SurfaceJet& upper, glm::dvec3 tangent, bool carried) noexcept;

    /**
     * @brief Computes tangent vectors on a parallel surface at a regular drop point.
     * @param base Base derivatives through order two, or sided first derivatives at zero offset.
     * @param distance Signed gap along the oriented normal.
     * @return U and V tangents or no value when singularity recovery is required.
     */
    [[nodiscard]] static std::optional<std::array<glm::dvec3, 2>> OffsetTangents(
        const SurfaceJet& base,
        double            distance) noexcept;

    /**
     * @brief Resolves one spatial derivative in the tangent plane before pole correction.
     * @param du U tangent of the offset surface.
     * @param dv V tangent of the offset surface.
     * @param tangent Spatial curve derivative at the drop point.
     * @return Parameter velocity or no value if the projected system cannot be solved.
     */
    [[nodiscard]] static std::optional<glm::dvec2>
    Velocity(glm::dvec3 du, glm::dvec3 dv, glm::dvec3 tangent) noexcept;
};

}

#endif
