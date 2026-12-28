/**
 * @file planar-seams.h
 * @brief Retains the original planar trim geometry independently of welded vertices.
 * @details Adapted from NVIDIA SMLib and SolidCore. See solid/NOTICE.
 */

#ifndef TS_SOLID_TOPO_PLANAR_SEAMS_H
#define TS_SOLID_TOPO_PLANAR_SEAMS_H

#include "seam-line.h"

#include <array>
#include <cstdint>
#include <span>
#include <utility>
#include <vector>
#include <glm/vec2.hpp>
#include <glm/vec3.hpp>

namespace XOS::TS::Solid {

struct Boundary;
class HeldBody;

namespace Detail {
struct PlanarStitch;
struct SeamProbe;

/**
 * @brief Geometry and local vertex radii retained by a planar sew operation.
 */
class PlanarSeams {
public:

    /**
     * @brief Reads the original spatial corner of each trim in directed use order.
     * @return Empty for coincident seams.
     */
    [[nodiscard]] std::span<const glm::dvec3> Corners() const noexcept {
        return corners_;
    }

    /**
     * @brief Reads tolerances in welded vertex order.
     * @return Empty for a uniform native zone.
     */
    [[nodiscard]] std::span<const double> Radii() const noexcept {
        return radii_;
    }

    /**
     * @brief Reads source coordinates preserved across world-space rounding.
     * @param use Directed trim index.
     * @param projected Coordinates reconstructed from the original corner.
     * @return Original unit-frame coordinates or the projection.
     */
    [[nodiscard]] glm::dvec2 Parameter(std::size_t use, glm::dvec2 projected) const noexcept;

    /**
     * @brief Tests that every original trim endpoint is inside its recorded vertex zone.
     * @param shell Checked closed incidence.
     * @return False for stale, nonfinite or incompatible records.
     */
    [[nodiscard]] bool Matches(const Boundary& shell) const noexcept;

    /**
     * @brief Selects one incident line in native edge direction.
     * @param shell Checked planar incidence.
     * @param edge Paired use indices.
     * @return First and last point on the retained spatial line.
     */
    [[nodiscard]] std::array<glm::dvec3, 2> Line(const Boundary& shell, glm::uvec2 edge)
        const noexcept;

    /**
     * @brief Looks up the bounded parameterization chosen for this edge.
     * @param edge Paired uses in either order.
     * @return Line borrowed from this record, or null for unsplit segments.
     */
    [[nodiscard]] const SeamLine* Span(glm::uvec2 edge) const noexcept;

    /**
     * @brief Returns the zone after the shell and full boundary exterior probes.
     * @param edge Paired use indices.
     * @return Edge tolerance in model units.
     */
    [[nodiscard]] double EdgeZone(glm::uvec2 edge) const noexcept;

private:

    friend struct PlanarStitch;
    friend class Solid::HeldBody;

    /**
     * @brief Original trim endpoints, allocated only for a nonzero displacement.
     */
    std::vector<glm::dvec3> corners_;

    /**
     * @brief Sparse original unit coordinates ordered by directed trim index.
     */
    std::vector<std::pair<std::uint32_t, glm::dvec2>> parameters_;

    /**
     * @brief Enclosing vertex tolerances in model units.
     */
    std::vector<double> radii_;

    /**
     * @brief One byte per use indicating which of the incident lines survived.
     */
    std::vector<unsigned char> primary_;

    /**
     * @brief Surviving split lines sorted by selected use index.
     */
    std::vector<std::pair<std::uint32_t, SeamLine>> lines_;

    /**
     * @brief Updated edge zones sorted by the lower paired use index.
     */
    std::vector<std::pair<std::uint32_t, double>> zones_;

    /**
     * @brief Measures the radius needed by the two endpoints of a new UV trim.
     * @param shell Checked planar topology.
     * @param id Directed trim to project.
     * @return Twice the maximum absolute plane residual.
     */
    [[nodiscard]] double ProjectionRadius(const Boundary& shell, std::uint32_t id) const noexcept;

    /**
     * @brief Updates a spatial line's radius when a UV trim is materialized.
     * @param shell Checked incidence.
     * @param id Directed trim to materialize.
     */
    void Project(const Boundary& shell, std::uint32_t id);

    /**
     * @brief Visits bounded face domains used for point classification along the exterior ray.
     * @param shell Sewn boundary.
     * @param probe Exterior ray, target edge and locked stitch bounds.
     * @return First intervening face, or UINT32_MAX for an edge hit.
     */
    [[nodiscard]] std::uint32_t Trace(const Boundary& shell, const SeamProbe& probe);

    /**
     * @brief Chooses the incident line to retain before copying its parameter bounds.
     * @param shell Validated incidence.
     * @param priority Incident order of the directed corners.
     */
    void Select(const Boundary& shell, std::span<const std::uint64_t> priority);

    /**
     * @brief Determines the exterior region and applies UV trim tolerances.
     * @param shell Sewn candidate before snapshot publication.
     * @param bounds Locked limits at the start of the final stitch pass.
     * @param turned Source orientation flags for displaced or reparameterized trims.
     * @return Whether rebuilding a transposed plane changed its trim coordinates.
     */
    [[nodiscard]] bool Resolve(
        const Boundary&                  shell,
        const std::array<glm::dvec3, 2>& bounds,
        std::span<const unsigned char>   turned);

    /**
     * @brief Restores analytic unit lengths after a source UV transposition.
     * @param shell Validated outward topology.
     * @param turned Faces turned for outward publication.
     * @param inward Whether the source exterior test picked the opposite region.
     * @return True if any stored unit coordinate was recomputed.
     */
    [[nodiscard]] bool
    Rebuild(const Boundary& shell, std::span<const unsigned char> turned, bool inward) noexcept;
};
}

}

#endif
