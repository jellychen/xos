/**
 * @file variable-next.h
 * @brief Advances a regular planar crossing through the intersector acceptance checks.
 * @details Adapted from SmFilletIntersector::ComputeNextPoint. See solid/NOTICE.
 */

#ifndef TS_SOLID_BLEND_VARIABLE_NEXT_H
#define TS_SOLID_BLEND_VARIABLE_NEXT_H

#include "variable-span.h"

namespace XOS::TS::Solid::Detail {

/**
 * @brief Complete inputs reused by the next call after acceptance.
 */
struct VariableCursor {
    VariableMarch march_;
    double        spine_, parameter_;
    double        angle_ = 0.;
};

/**
 * @brief Outcome of a proposed step before external step-size adaptation.
 */
struct VariableAdvance {
    VariableCursor next_;
    double         distance_{}, angle_{}, deviation_{};
    bool           clipped_{}, blocked_{}, solved_{}, evaluated_{}, adjusted_{}, accepted_{};
};

/**
 * @brief Re-estimates a rapidly changing starting velocity at a through point.
 * @param chain Active extensions left by the preceding probes.
 * @param start Starting station with the original UV velocities.
 * @param end Proposed next station.
 * @param direction Orientation relative to the support normals.
 * @return Whether the starting velocity changed, absent on a failed solve.
 */
[[nodiscard]] inline std::optional<bool> AdjustVariableRates(
    VariableIntersection& chain,
    VariableCursor&       start,
    const VariableMarch&  end,
    double                direction) {
#if defined(__clang__)
#pragma clang fp contract(off)
#endif
    auto& current = start.march_;
    for (unsigned i = 0; i < 2; ++i) {
        const auto a = glm::length(current.rails_[i].rate_);
        const auto b = glm::length(end.rails_[i].rate_);
        if (!(a > 3. * b || b > 3. * a)) {
            continue;
        }
        auto probe    = current;
        probe.step_   = 1.e-5;
        probe.offset_ = *chain.radius_ * chain.signs_[0];
        double     step;
        const auto root = probe.Step(chain, start.spine_, step);
        if (!root) {
            return {};
        }
        if (!root->accepted_) {
            break;
        }
        /* ComputeNextPoint uses the large step's UVs with the small step's law parameter. */
        probe.rails_      = end.rails_;
        const auto sample = EvaluateVariableCrossing(chain, probe, root->parameters_[4], direction);
        if (!sample) {
            return {};
        }
        const auto tangent = VariableDifference(sample->supports_[0].point_, current.center_, step);
        if (!tangent) {
            return {};
        }
        current.tangent_ = *tangent;
        for (unsigned j = 0; j < 2; ++j) {
            const auto rate = ProjectRate(sample->supports_[j], *tangent);
            if (!rate) {
                return {};
            }
            auto& previous = current.rails_[j].rate_;
            if (glm::length(*rate) < glm::length(previous)) {
                previous = *rate;
            }
        }
        return true;
    }
    return false;
}

/**
 * @brief Proposes a crossing, checking turn, forward progression and both Hermite rails.
 * @param chain Scratch state retained across trials, including geometric rejections.
 * @param start Previous crossing, with a possible derivative correction at a through point.
 * @param direction Tracing orientation relative to the ordered support normals.
 * @param angleLimit Maximum tangent turn in radians.
 * @param tolerance Spatial span tolerance.
 * @param through Whether an intervening through point clipped the original request.
 * @return Trial classification or no value for an unsupported or invalid calculation.
 */
[[nodiscard]] inline std::optional<VariableAdvance> NextVariablePoint(
    VariableIntersection& chain,
    VariableCursor&       start,
    double                direction,
    double                angleLimit,
    double                tolerance,
    bool                  through) {
#if defined(__clang__)
#pragma clang fp contract(off)
#endif
    const auto& current = start.march_;
    if (!(current.step_ > 0.) || !(tolerance > 0.) || !(angleLimit >= 0.) ||
        !std::isfinite(start.parameter_) || !std::isfinite(start.spine_) ||
        !std::isfinite(tolerance) || !std::isfinite(angleLimit) || std::abs(direction) != 1.) {
        return {};
    }
    VariableAdvance result{};
    const auto      root = current.Step(
        chain,
        start.spine_,
        result.distance_,
        [&](const auto&, const VariablePrediction& prediction, bool, double) {
            result.blocked_ = prediction.blocked_;
            result.clipped_ = prediction.support_.has_value();
        });
    if (!root) {
        return {};
    }
    if (!root->accepted_) {
        return result;
    }
    result.solved_ = true;
    auto& next     = result.next_;
    next.march_    = current;
    next.spine_    = root->parameters_[4];
    auto& march    = next.march_;
    for (unsigned i = 0; i < 2; ++i) {
        march.rails_[i].point_ = {root->parameters_[2 * i], root->parameters_[2 * i + 1]};
    }
    march.step_         = 1.e-5;
    const auto crossing = EvaluateVariableCrossing(chain, march, next.spine_, direction);
    if (!crossing) {
        return {};
    }
    result.evaluated_ = true;
    next.angle_       = crossing->angle_;
    march.center_     = crossing->supports_[0].point_;
    march.tangent_    = crossing->tangent_;
    for (unsigned i = 0; i < 2; ++i) {
        march.rails_[i].rate_ = crossing->rates_[i];
    }
    const double step = result.distance_;
    march.step_       = step;
    march.offset_     = *chain.radius_ * chain.signs_[0];
    result.angle_     = VectorAngle(current.tangent_, march.tangent_);
    const auto p      = glm::abs(march.center_);
    if (result.angle_ > angleLimit && step > 1.e-12 * 1000. &&
        glm::distance(current.center_, march.center_) >
            1.e-12 * 1000. * (1. + std::max({p.x, p.y, p.z}))) {
        return result;
    }
    const auto&  first   = current.rails_[0];
    const double squared = glm::dot(first.rate_, first.rate_);
    if (squared >= 1.e-24 &&
        glm::dot(march.rails_[0].point_ - first.point_, first.rate_) / squared < 0.) {
        return result;
    }
    next.parameter_ = start.parameter_ + step;
    if (!std::isfinite(next.parameter_)) {
        return {};
    }
    if (through) {
        const auto adjusted = AdjustVariableRates(chain, start, march, direction);
        if (!adjusted) {
            return {};
        }
        result.adjusted_ = *adjusted;
        march.offset_    = *chain.radius_ * chain.signs_[0];
        if (*adjusted) {
            tolerance *= 10.;
        }
    }
    const auto maximum =
        VariableSpanDeviation(chain, current, march, step, tolerance, result.adjusted_);
    if (!maximum) {
        return {};
    }
    result.deviation_ = std::sqrt(*maximum);
    result.accepted_  = !(*maximum > tolerance * tolerance && step > 1.e-12 * 100.);
    return result;
}

}

#endif
