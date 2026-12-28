/**
 * @file variable-stride.h
 * @brief Retains planar trace state during the step search for each new station.
 * @details Adapted from SmSurfaceIntersector::TraceCurve. See solid/NOTICE.
 */

#ifndef TS_SOLID_BLEND_VARIABLE_STRIDE_H
#define TS_SOLID_BLEND_VARIABLE_STRIDE_H

#include "variable-next.h"

namespace XOS::TS::Solid::Detail {

/**
 * @brief Search phase at the start of a proposed advance.
 */
enum class VariableSearch {
    INITIAL,
    SHRINK,
    GROW,
    RESTORE,
    STOP
};

/**
 * @brief Local continuation between external endpoint and through-point events.
 * @details The requested distance survives clipping. A rejected growth trial restores
 * the prior distance by division and solves again, even when the distance is unchanged.
 */
struct VariableStride {
    VariableCursor current_;
    double         direction_, angleLimit_, tolerance_;
    bool           through_;
    VariableSearch phase_    = VariableSearch::INITIAL;
    double         previous_ = 0.;

    /**
     * @brief Replaces a trial endpoint with a prescribed point and rescales its accumulated span.
     * @param chain Live chart and radius state after the trial.
     * @param start Cursor before the trial, retaining its requested distance.
     * @param candidate Unsnapped endpoint, retained separately during a growth attempt.
     * @param uv Prescribed parameters on both supports.
     * @param spine Prescribed law parameter.
     * @param through Whether the next step starts on a through point.
     * @return True when the replacement station has a regular tangent and a positive span.
     */
    [[nodiscard]] bool Snap(
        VariableIntersection&            chain,
        const VariableCursor&            start,
        const VariableCursor&            candidate,
        const std::array<glm::dvec2, 2>& uv,
        double                           spine,
        bool                             through) {
#if defined(__clang__)
#pragma clang fp contract(off)
#endif
        auto  point = start;
        auto& march = point.march_;
        for (unsigned i = 0; i < 2; ++i) {
            march.rails_[i].point_ = uv[i];
        }
        march.step_        = 1.e-5;
        const auto station = EvaluateVariableCrossing(chain, march, spine, direction_);
        if (!station) {
            return false;
        }
        const auto center = station->supports_[0].point_;
        const auto step   = VariableThroughStep(
            start.parameter_,
            candidate.parameter_,
            start.march_.center_,
            candidate.march_.center_,
            center);
        if (!step || !std::isfinite(start.parameter_ + *step)) {
            return false;
        }
        point.angle_     = station->angle_;
        point.spine_     = spine;
        point.parameter_ = start.parameter_ + *step;
        march.step_      = start.march_.step_;
        march.center_    = center;
        march.tangent_   = station->tangent_;
        march.offset_    = *chain.radius_ * chain.signs_[0];
        for (unsigned i = 0; i < 2; ++i) {
            march.rails_[i].rate_ = station->rates_[i];
        }
        current_ = point;
        through_ = through;
        phase_   = VariableSearch::INITIAL;
        return true;
    }

    /**
     * @brief Runs one candidate and schedules the next attempt.
     * @param chain Mutable charts, law and spine retained across trials.
     * @return Raw candidate before endpoint snapping, absent on failure or a stopped trace.
     */
    [[nodiscard]] std::optional<VariableAdvance> Trial(VariableIntersection& chain) {
#if defined(__clang__)
#pragma clang fp contract(off)
#endif
        if (phase_ == VariableSearch::STOP) {
            return {};
        }
        auto& march = current_.march_;
        if (phase_ == VariableSearch::INITIAL && std::abs(march.step_) <= 1.e-12) {
            march.step_ = 100. * tolerance_;
        }
        const double requested = march.step_;
        auto         result =
            NextVariablePoint(chain, current_, direction_, angleLimit_, tolerance_, through_);
        if (!result) {
            phase_ = VariableSearch::STOP;
            return {};
        }
        if (chain.radius_) {
            march.offset_ = *chain.radius_ * chain.signs_[0];
        }
        if (phase_ == VariableSearch::GROW) {
            const auto candidate =
                result->accepted_ ? std::optional{result->next_.parameter_} : std::nullopt;
            if (RetryVariableStep(previous_, candidate, march.step_)) {
                phase_ = VariableSearch::RESTORE;
                return result;
            }
        } else if (!result->accepted_) {
            if (phase_ == VariableSearch::RESTORE ||
                (phase_ == VariableSearch::INITIAL && result->blocked_ &&
                 requested < tolerance_ * 100.)) {
                phase_ = VariableSearch::STOP;
                return result;
            }
            march.step_ /= 1.5;
            phase_ = march.step_ < 1.e-12 * 100. ? VariableSearch::STOP : VariableSearch::SHRINK;
            return result;
        }
        if (!result->clipped_ &&
            (phase_ == VariableSearch::GROW ||
             (phase_ == VariableSearch::INITIAL && result->deviation_ < tolerance_ / 8. &&
              result->angle_ < angleLimit_ / 4.))) {
            previous_ = result->next_.parameter_;
            march.step_ *= 1.5;
            phase_ = VariableSearch::GROW;
            return result;
        }
        const auto   p     = glm::abs(march.center_);
        const double limit = 1.e-12 * 100. * (1. + std::max({p.x, p.y, p.z}));
        if (requested < 1.e-12 * 100. ||
            glm::distance(result->next_.march_.center_, march.center_) < limit) {
            phase_ = VariableSearch::STOP;
            return result;
        }
        current_              = result->next_;
        current_.march_.step_ = requested;
        through_              = false;
        phase_                = VariableSearch::INITIAL;
        return result;
    }
};

}

#endif
