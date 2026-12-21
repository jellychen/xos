/**
 * @file domain.h
 * @brief Describes native parameter intervals and periodic directions.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_SURFACE_DOMAIN_H
#define TS_SOLID_SURFACE_DOMAIN_H

#include <array>
#include <optional>

#include <glm/vec2.hpp>

namespace XOS::TS::Solid {

/**
 * @brief A parameter rectangle with optional bounds along either direction.
 */
struct ParameterDomain {
    /**
     * @brief Native interval per axis, empty for an infinite direction.
     */
    std::array<std::optional<glm::dvec2>, 2> range_{};

    /**
     * @brief Positive seam periods, zero for nonperiodic directions.
     */
    glm::dvec2 period_{0.};

    /**
     * @brief Restricts nonperiodic coordinates during parameter inversion.
     * @param uv Candidate parameter pair.
     * @return Parameters after enforcing finite nonperiodic bounds.
     */
    [[nodiscard]] glm::dvec2 Clamp(glm::dvec2 uv) const noexcept;

    /**
     * @brief Moves periodic coordinates outside the active interval back across the seam.
     * @param uv Native coordinates.
     * @return Seam preserving representative.
     */
    [[nodiscard]] glm::dvec2 Wrap(glm::dvec2 uv) const noexcept;
};

}

#endif
