/**
 * @file roll-station.h
 * @brief Stores the crossing point, tangent and both parameter velocities of a fillet pair.
 * @details Adapted from NVIDIA USD BRep SmSurfaceIntersector. See solid/NOTICE.
 */

#ifndef TS_SOLID_BLEND_ROLL_STATION_H
#define TS_SOLID_BLEND_ROLL_STATION_H

#include "fillet-roll.h"
#include "roll-prediction.h"

namespace XOS::TS::Solid::Detail {

/**
 * @brief Regular crossing of two orthogonal rolls in decreasing radius order.
 */
struct RollStation {
    /**
     * @brief Analytic midpoint of the two surfaces and unit tangent toward the common rail.
     */
    glm::dvec3 point_, tangent_;

    /**
     * @brief Coordinates on each roll followed by their derivatives per unit arc length.
     */
    glm::dvec2 first_, second_, first_rate_, second_rate_;

    /**
     * @brief Intersects the small roll's side generator with the large cylinder.
     * @param large Larger fillet support.
     * @param small Smaller fillet with a perpendicular axis.
     * @param tolerance Positive intersection distance in model units.
     * @return First transverse station or no value for an unresolved or invalid pair.
     */
    [[nodiscard]] static std::optional<RollStation>
    Start(const FilletRoll& large, const FilletRoll& small, double tolerance);

    /**
     * @brief Evaluates an ordered, nonsingular crossing and its two UV tangents.
     * @param large Larger fillet support.
     * @param small Smaller fillet support.
     * @param a Coordinates on the first roll.
     * @param b Coordinates on the second roll.
     * @return Regular crossing or no value for a singular tangent or invalid inputs.
     */
    [[nodiscard]] static std::optional<RollStation>
    At(const FilletRoll& large, const FilletRoll& small, glm::dvec2 a, glm::dvec2 b) noexcept;

    /**
     * @brief Advances each UV along its tangent without leaving either parameter rectangle.
     * @param step Positive trial distance in model units.
     * @return Predicted UVs and clipped distance, or no value if the step cannot advance.
     */
    [[nodiscard]] std::optional<RollPrediction> Predict(double step) const noexcept;
};

}

#endif
