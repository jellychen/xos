/**
 * @file surface-cell.h
 * @brief Stores one bounded Bezier leaf of a tensor surface query.
 * @details C++20 adaptation of NVIDIA USD BRep v1.0.1 SMLib. See solid/NOTICE.
 */

#ifndef TS_SOLID_QUERY_SURFACE_CELL_H
#define TS_SOLID_QUERY_SURFACE_CELL_H

#include "polar-box.h"

#include "solid/surface/surface.h"

namespace XOS::TS::Solid::Detail {

/**
 * @brief Native parameter range and the two expanded spatial bounds used for line clipping.
 */
struct SurfaceCell {
    glm::dvec2                start_{}, end_{};
    glm::dvec3                low_{}, high_{};
    std::array<glm::dvec3, 3> axes_{};
    glm::dvec3                lower_{}, upper_{};
    PolarBox                  polar_;

    /**
     * @brief Shares the immutable leaf sequence between queries on the same geometry.
     * @param surface Owner of the cache.
     * @return A borrowed view, empty on failure.
     */
    [[nodiscard]] static std::span<const SurfaceCell> Cached(const Surface& surface);

    /**
     * @brief Checks the distance predicate for a clipped line endpoint.
     * @param point Candidate position.
     * @param distance Absolute pseudo box expansion.
     * @return True when none of the expanded planes exclude the point.
     */
    [[nodiscard]] bool Contains(glm::dvec3 point, double distance) const noexcept;

    /**
     * @brief Clips an infinite line against the expanded world and oriented bounds.
     * @param origin World line origin.
     * @param direction Nonzero line direction.
     * @param tolerance World box and final parameter expansion tolerance.
     * @param distance Oriented box expansion tolerance.
     * @return Signed parameter limits or no value when either bound rejects the line.
     */
    [[nodiscard]] std::optional<glm::dvec2>
    Clip(glm::dvec3 origin, glm::dvec3 direction, double tolerance, double distance) const noexcept;
};

/**
 * @brief Builds the SMLib cache leaves for a clamped rational tensor in its natural domain.
 * @param surface Immutable source surface.
 * @param cells Reusable output buffer, cleared on failure.
 * @param normals Build polar boxes for line intersection queries.
 * @return False for unsupported, singular or nonfinite input.
 */
[[nodiscard]] bool
SurfaceCells(const Surface& surface, std::vector<SurfaceCell>& cells, bool normals = false);

}

#endif
