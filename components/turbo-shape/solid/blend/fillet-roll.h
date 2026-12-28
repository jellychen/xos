/**
 * @file fillet-roll.h
 * @brief Builds the analytic support of a straight constant-radius corner fillet.
 * @details Adapted from NVIDIA USD BRep SmFilletSolver and SmCone. See solid/NOTICE.
 */

#ifndef TS_SOLID_BLEND_FILLET_ROLL_H
#define TS_SOLID_BLEND_FILLET_ROLL_H

#include "solid/query/roll-chart.h"

#include <array>
#include <optional>

namespace XOS::TS::Solid::Detail {

/**
 * @brief A cylindrical support with a unit parameter square and its retained polar conversion.
 */
struct FilletRoll {
    using Segment = std::array<glm::dvec3, 2>;

    /**
     * @brief Rational patch with the generator along U and a single circular span along V.
     */
    Surface surface_;

    /**
     * @brief Analytic placement used by the local contact solver.
     */
    RollChart chart_;

    /**
     * @brief Mean radius at the two endpoints and midpoint of the projected polar section.
     */
    double polar_radius_;

    /**
     * @brief Extends three parallel segments by half their length at each end and fits a
     * single-span cylinder.
     * @param centers Centers of the rolling sphere in increasing generator order.
     * @param first Contact points on the first plane, paired with the centers.
     * @param second Contact points on the second plane in the same order.
     * @return Oriented cylindrical patch or no value for invalid rails or an unsupported section.
     */
    [[nodiscard]] static std::optional<FilletRoll>
    Create(const Segment& centers, const Segment& first, const Segment& second);

    /**
     * @brief Extrapolates one intersection step and clips it to the unit square.
     * @param previous Last accepted position in the roll chart.
     * @param candidate Next corrected position before the mutual normal test.
     * @return A bounded seed borrowing this roll until its next edit, or no value outside the
     * chart.
     */
    [[nodiscard]] std::optional<SurfaceSeed> Predict(glm::dvec2 previous, glm::dvec2 candidate)
        const& noexcept;

    /**
     * @brief Prevents borrowing the surface of a temporary cylinder.
     * @param previous Previously accepted parameter pair.
     * @param candidate Corrected parameter pair.
     */
    std::optional<SurfaceSeed> Predict(glm::dvec2 previous, glm::dvec2 candidate) const&& = delete;
};

}

#endif
