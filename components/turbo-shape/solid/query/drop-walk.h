/**
 * @file drop-walk.h
 * @brief Tracks regular local projection trials between seam or pole events.
 */

#ifndef TS_SOLID_QUERY_DROP_WALK_H
#define TS_SOLID_QUERY_DROP_WALK_H

#include "drop-frame.h"
#include "drop-origin.h"
#include "drop-step.h"
#include "solid/curve/curve.h"

#include <vector>

namespace XOS::TS::Solid::Detail {

/**
 * @brief Owns projection candidates while borrowing one surface evaluator and spatial curve.
 */
class DropWalk {
public:

    /**
     * @brief Binds a regular projection run.
     * @param patch Support evaluator with the original surface representation.
     * @param edge Spatial curve in its original parameterization.
     * @param low Lower corner of the active domain.
     * @param high Upper corner of the active domain.
     * @param tolerance Boundary tolerances in U and V.
     */
    DropWalk(
        TensorEvaluator& patch,
        const Curve&     edge,
        glm::dvec2       low,
        glm::dvec2       high,
        glm::dvec2       tolerance) noexcept;

    /**
     * @brief Starts an open polynomial projection directly from the spatial curve.
     * @param parameter Initial curve parameter.
     * @param approximation Spatial approximation tolerance.
     * @return Search stages on success, leaving the previous walk intact on failure.
     */
    [[nodiscard]] std::optional<DropOrigin> BeginProjected(
        double parameter,
        double approximation) noexcept;

    /**
     * @brief Starts a new run at a projected point and clears previous candidates on success.
     * @param parameter Curve parameter.
     * @param uv Known initial projection.
     * @return False on invalid data or an unsupported initial projection.
     */
    [[nodiscard]] bool Begin(double parameter, glm::dvec2 uv) noexcept;

    /**
     * @brief Solves a candidate without advancing past the current interval.
     * @param end Trial parameter strictly after the current start.
     * @return Prediction and local minimum, absent on invalid input or failed projection.
     */
    [[nodiscard]] std::optional<DropStep> Trial(double end);

    /**
     * @brief Promotes a solved endpoint and drops all earlier candidates.
     * @param parameter Exact parameter of the accepted trial.
     * @return False if the trial is unavailable, preserving the run.
     */
    [[nodiscard]] bool Accept(double parameter) noexcept;

    /**
     * @brief Reads the start before testing a new trial.
     * @return Current state or no value before a successful start.
     */
    [[nodiscard]] const std::optional<DropFrame>& Current() const noexcept {
        return current_;
    }

    /**
     * @brief Reads the most recent pending endpoint.
     * @return Borrowed frame or null when there are no pending trials.
     */
    [[nodiscard]] const DropFrame* Pending() const noexcept {
        return pending_.empty() ? nullptr : &pending_.back();
    }

private:

    friend struct DropSchedule;

    /**
     * @brief Checks endpoint deviation before adding a candidate to the stack.
     * @param end Increasing trial parameter.
     * @param approximation Spatial tolerance or zero for an unchecked local trial.
     * @param periods Native period per closed axis, zero on open axes.
     * @param accepted True only when the candidate is retained.
     * @return Raw solution even for a normal-line miss, empty for a failed solve.
     */
    [[nodiscard]] std::optional<DropStep>
    Probe(double end, double approximation, glm::dvec2 periods, bool& accepted);

    TensorEvaluator&         patch_;
    const Curve&             edge_;
    glm::dvec2               low_, high_, tolerance_;
    bool                     weighted_;
    std::optional<DropFrame> current_;
    std::vector<DropFrame>   pending_;
};

}

#endif
