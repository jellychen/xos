/**
 * @file surface-pair.h
 * @brief Solves local two-surface normal and signed distance problems.
 * @details Adapted from NVIDIA USD BRep SmSurface::LocalSurfaceSolve. See solid/NOTICE.
 */

#ifndef TS_SOLID_QUERY_SURFACE_PAIR_H
#define TS_SOLID_QUERY_SURFACE_PAIR_H

#include "surface-seed.h"

#include <optional>

namespace XOS::TS::Solid {

/**
 * @brief Selects the normal equations and handling of constrained extrema.
 */
enum class SurfacePairMode {
    /**
     * @brief Require a solution of the common normal equations.
     */
    NORMAL,
    /**
     * @brief Permit a boundary result when seeking a local minimum.
     */
    MINIMUM,
    /**
     * @brief Permit a boundary result when seeking a local maximum.
     */
    MAXIMUM,
    /**
     * @brief Seek parallel tangent planes with separation along a given direction.
     */
    DIRECTED
};

/**
 * @brief Parameter pairs on two original, unmodified surfaces.
 */
struct SurfacePairHit {
    /**
     * @brief U and V on the first and second patches in argument order.
     */
    glm::dvec2 first_, second_;

    /**
     * @brief Cartesian separation in model units, signed from first to second for a directed solve.
     */
    double distance_;
};

/**
 * @brief Finds a local normal or directed separation on two bounded NURBS surfaces.
 * @param first First surface, initial parameter pair and optional search rectangle.
 * @param second Second surface, initial parameter pair and optional search rectangle.
 * @param mode Stationary point or signed directional search.
 * @param direction Finite nonzero direction for a signed solve. Magnitude is preserved.
 * @return Local candidate or no value on failure. No global extremum is implied.
 */
[[nodiscard]] std::optional<SurfacePairHit> SolveSurfacePair(
    const SurfaceSeed& first,
    const SurfaceSeed& second,
    SurfacePairMode    mode      = SurfacePairMode::NORMAL,
    glm::dvec3         direction = {}) noexcept;
}

#endif
