/**
 * @file drop-step.h
 * @brief Advances a projected curve to its next local minimum.
 */

#ifndef TS_SOLID_QUERY_DROP_STEP_H
#define TS_SOLID_QUERY_DROP_STEP_H

#include "drop-jet.h"
#include "point-solve.h"

namespace XOS::TS::Solid::Detail {

/**
 * @brief Trial parameters before and after the bounded point solve.
 */
struct DropStep {
    /**
     * @brief Clipped Taylor prediction and the resulting local minimum.
     */
    glm::dvec2   seed_;
    PointMinimum minimum_;

    /**
     * @brief Advances from a sided start jet before seam and pole corrections.
     * @param patch Evaluator for the original support.
     * @param start Projected point and velocity at the start parameter.
     * @param surface Sided surface derivatives at the start point.
     * @param acceleration Spatial curve second derivative at the start parameter.
     * @param parameter Next curve parameter.
     * @param target Spatial curve position at the next parameter.
     * @param low Lower corner of the active UV domain.
     * @param high Upper corner of the active UV domain.
     * @return Local candidate or no value on invalid data or evaluation failure.
     */
    [[nodiscard]] static std::optional<DropStep> Solve(
        TensorEvaluator&  patch,
        const DropJet&    start,
        const SurfaceJet& surface,
        glm::dvec3        acceleration,
        double            parameter,
        glm::dvec3        target,
        glm::dvec2        low,
        glm::dvec2        high) noexcept;
};

}

#endif
