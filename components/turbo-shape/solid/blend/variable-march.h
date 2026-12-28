/**
 * @file variable-march.h
 * @brief Advances a regular planar fillet intersection from an existing station.
 * @details Adapted from SmFilletSolver::StepSolve and SmVariableRadiusFS. See solid/NOTICE.
 */

#ifndef TS_SOLID_BLEND_VARIABLE_MARCH_H
#define TS_SOLID_BLEND_VARIABLE_MARCH_H

#include "variable-boundary.h"

namespace XOS::TS::Solid::Detail {

/**
 * @brief Geometric and numerical inputs of one rolling-sphere step.
 */
struct VariableMarch {
    /* Surface UVs, tangent rates and admissible domains at the current station. */
    std::array<VariableRail, 2> rails_;
    /* Current center, tangent, requested signed step and first signed offset. */
    glm::dvec3 center_, tangent_;
    double     step_, offset_;
    /* Surface extension factor and partial-solution tolerance. */
    double extension_, tolerance_;

    /**
     * @brief Handles a clipped step and carries its active offsets into the Newton fallback.
     * @param chain Scratch geometry shared by all attempts at the current station.
     * @param parameter Spine parameter at this station.
     * @param distance Receives the corrected step on a boundary hit.
     * @param observe Optional observer of the step branch and final parameters.
     * @return Accepted or rejected solution. A blocked direction is a rejection.
     */
    template <class Observer = std::nullptr_t>
    [[nodiscard]] std::optional<VariableSolution> Step(
        VariableIntersection& chain,
        double                parameter,
        double&               distance,
        Observer              observe = nullptr) const {
        const auto prediction = PredictVariableStep(rails_, step_);
        if (!prediction) {
            return {};
        }
        distance          = step_;
        const auto finish = [&](VariableSolution solution, bool boundary) {
            if constexpr (!std::is_same_v<Observer, std::nullptr_t>) {
                observe(solution, *prediction, boundary, distance);
            }
            return solution;
        };
        if (prediction->blocked_) {
            return finish({}, false);
        }
        double offset = offset_;
        if (prediction->support_) {
            const auto hit =
                IntersectVariableBoundary(chain, rails_, step_, parameter, tolerance_, *prediction);
            if (!hit || !chain.radius_) {
                return {};
            }
            if (hit->solution_.accepted_) {
                distance = hit->step_;
                return finish(hit->solution_, true);
            }
            offset = *chain.radius_ * chain.signs_[0];
        }
        const auto root = SolvePlane(chain, prediction->uv_, offset, nullptr);
        if (!root) {
            return {};
        }
        return finish(*root, false);
    }

    /**
     * @brief Predicts and solves both support parameters and the spine parameter.
     * @param chain Mutable solve context, retaining the extensions and final radius.
     * @param observe Optional numerical trial observer.
     * @return Solve outcome, absent if blocked or if any evaluation fails.
     */
    template <class Observer = std::nullptr_t>
    [[nodiscard]] std::optional<VariableSolution> Advance(
        VariableIntersection& chain,
        Observer              observe = nullptr) const {
        const auto prediction = PredictVariableStep(rails_, step_);
        if (!prediction || prediction->blocked_) {
            return {};
        }
        return SolvePlane(chain, prediction->uv_, offset_, observe);
    }

    /**
     * @brief Solves the interior system at a predicted step or a prescribed plane with zero step.
     * @param chain Current support and spine extensions.
     * @param uv Bounded UV seed.
     * @param offset Active signed distance on the first support.
     * @param observe Optional numerical trial observer.
     * @return Final root or no value on evaluation failure.
     */
    template <class Observer>
    [[nodiscard]] std::optional<VariableSolution> SolvePlane(
        VariableIntersection&            chain,
        const std::array<glm::dvec2, 2>& uv,
        double                           offset,
        Observer                         observe) const {
        const auto point = chain.OffsetPoint(0, uv[0], offset);
        if (!point) {
            return {};
        }
        const auto seed = chain.Initialize(*point, extension_);
        if (!seed) {
            return {};
        }
        using Row = VariableSystem::Row;
        const Row initial{uv[0].x, uv[0].y, uv[1].x, uv[1].y, seed->parameter_};
        const Row low{
            rails_[0].low_.x,
            rails_[0].low_.y,
            rails_[1].low_.x,
            rails_[1].low_.y,
            seed->bounds_.x};
        const Row high{
            rails_[0].high_.x,
            rails_[0].high_.y,
            rails_[1].high_.x,
            rails_[1].high_.y,
            seed->bounds_.y};
        return chain.Solve(
            initial, low, high, VariableTrialPlane(center_, tangent_, step_), tolerance_, observe);
    }
};

}

#endif
