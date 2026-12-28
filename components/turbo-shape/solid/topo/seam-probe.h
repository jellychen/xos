/**
 * @file seam-probe.h
 * @brief Declares the finite ray used by planar exterior classification.
 */

#ifndef TS_SOLID_TOPO_SEAM_PROBE_H
#define TS_SOLID_TOPO_SEAM_PROBE_H

#include <array>
#include <cstdint>
#include <glm/vec2.hpp>
#include <glm/vec3.hpp>

namespace XOS::TS::Solid {

struct Boundary;

namespace Detail {

class PlanarSeams;

/**
 * @brief Carries one region query without storing search state in the sewn body.
 */
struct SeamProbe {
    /**
     * @brief Box fixed before cutting and welding the current set of trims.
     */
    const std::array<glm::dvec3, 2>& bounds_;

    /**
     * @brief Origin, target and directed edge pair for this probe.
     */
    glm::dvec3 origin_;
    glm::dvec3 target_;
    glm::uvec2 edge_;

    /**
     * @brief Whether the supplied ray has already been normalized once.
     */
    bool unit_;

    /**
     * @brief Samples the increasing native parameter of a retained straight edge.
     * @param seams Current spatial lines.
     * @param shell Checked candidate.
     * @param edge Paired edge uses.
     * @param fraction Relative position in the interval.
     * @return Point used by exterior classification.
     */
    [[nodiscard]] static glm::dvec3 Sample(
        const PlanarSeams& seams,
        const Boundary&    shell,
        glm::uvec2         edge,
        double             fraction) noexcept;

    /**
     * @brief Chooses the nearest of the five reference samples on each eligible edge.
     * @param shell Checked incidence and resolved lines.
     * @param skipRaised Ignore elevated edge tolerances on the full boundary pass.
     * @return True when a finite target was found.
     */
    [[nodiscard]] bool Nearest(const Boundary& shell, bool skipRaised) noexcept;

    /**
     * @brief Reconstructs the unit vector through the sphere spanning the locked box.
     * @return Ray direction for intersection tests.
     */
    [[nodiscard]] glm::dvec3 Direction() const noexcept;

    /**
     * @brief Resolves the edge projection when a nearby plane competes for the first hit.
     * @param shell Checked candidate.
     * @param direction Normalized ray.
     * @return Ray parameter at the projected edge point.
     */
    [[nodiscard]] double Distance(const Boundary& shell, glm::dvec3 direction) const noexcept;

    /**
     * @brief Compares face visits during the spatial search.
     * @param shell Sewn shell with original face order.
     * @param first Face whose projection may raise the edge tolerance.
     * @param second Competing plane through the spatial edge.
     * @return True if the first face is visited earlier.
     */
    [[nodiscard]] bool Before(const Boundary& shell, std::uint32_t first, std::uint32_t second)
        const;
};
}
}

#endif
