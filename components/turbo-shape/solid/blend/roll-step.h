/**
 * @file roll-step.h
 * @brief Advances a pair of cylindrical fillets on a prescribed normal plane.
 * @details Adapted from NVIDIA USD BRep SmSurface and SmSSPIntersectENFO. See solid/NOTICE.
 */

#ifndef TS_SOLID_BLEND_ROLL_STEP_H
#define TS_SOLID_BLEND_ROLL_STEP_H

#include "fillet-roll.h"

namespace XOS::TS::Solid::Detail {

/**
 * @brief Trial intersection before the final separation check on the two supports.
 */
struct RollStep {
    /**
     * @brief Source of the plane origin after the predictor has clipped its parameter step.
     */
    enum class Anchor {
        MIDPOINT,
        FIRST,
        SECOND
    };

    /**
     * @brief Newton parameters in the original roll charts.
     */
    glm::dvec2 first_, second_;

    /**
     * @brief Unit tangent used for subsequent section correction.
     */
    glm::dvec3 normal_;

    /**
     * @brief Refines two roll parameters on a plane through the predicted section.
     * @param first Cylinder supplying the first two unknowns.
     * @param second Cylinder supplying the last two unknowns.
     * @param a Trial coordinates on the first unit square.
     * @param b Trial coordinates on the second unit square.
     * @param normal Plane normal supplied by the previous intersection tangent.
     * @param anchor Point used to anchor the plane before iteration.
     * @param tolerance Positive geometric tolerance before the final gap check.
     * @return Initial Newton candidate before gap correction, or no value on failed convergence.
     */
    [[nodiscard]] static std::optional<RollStep> Solve(
        const FilletRoll& first,
        const FilletRoll& second,
        glm::dvec2        a,
        glm::dvec2        b,
        glm::dvec3        normal,
        Anchor            anchor,
        double            tolerance) noexcept;
};

}

#endif
