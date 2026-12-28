/**
 * @file roll-correction.h
 * @brief Retains the measured outcome of a cylindrical intersection correction.
 * @details Adapted from NVIDIA USD BRep SmSurface::LocalSurfaceIntersect. See solid/NOTICE.
 */

#ifndef TS_SOLID_BLEND_ROLL_CORRECTION_H
#define TS_SOLID_BLEND_ROLL_CORRECTION_H

#include "fillet-roll.h"

#include <optional>

namespace XOS::TS::Solid::Detail {

/**
 * @brief Gap and best parameter pairs after a section solve and a common normal solve.
 */
struct RollCorrection {
    /**
     * @brief Best measured pair, including the original candidate if neither solve improved it.
     */
    SurfacePairHit hit_;

    /**
     * @brief Separation at entry and after the constrained section solve, in model units.
     */
    double initial_distance_, plane_distance_;

    /**
     * @brief Whether the constrained section and unrestricted normal solves returned candidates.
     */
    bool plane_solved_, normal_solved_;

    /**
     * @brief True only if the final separation is strictly below the requested tolerance.
     */
    bool accepted_;

    /**
     * @brief Refines an existing surface intersection candidate on nearly parallel cylinders.
     * @param first First cylindrical support, borrowed for this call.
     * @param second Other cylindrical support, borrowed for this call.
     * @param a Initial UV on the first roll after boundary and plane iteration.
     * @param b Initial UV on the second roll after boundary and plane iteration.
     * @param normal Plane normal already unitized for the initial intersection.
     * @param tolerance Positive final gap limit in model units.
     * @return A measured candidate including its acceptance flag, or no value for invalid data.
     */
    [[nodiscard]] static std::optional<RollCorrection> Solve(
        const FilletRoll& first,
        const FilletRoll& second,
        glm::dvec2        a,
        glm::dvec2        b,
        glm::dvec3        normal,
        double            tolerance) noexcept;
};

}

#endif
