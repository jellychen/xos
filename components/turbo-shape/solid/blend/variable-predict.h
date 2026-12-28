/**
 * @file variable-predict.h
 * @brief Predicts and clips a rolling-sphere step on two support charts.
 * @details Adapted from SMLib SmExtent2d and SmFilletSolver. See solid/NOTICE.
 */

#ifndef TS_SOLID_BLEND_VARIABLE_PREDICT_H
#define TS_SOLID_BLEND_VARIABLE_PREDICT_H

#include <glm/glm.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <optional>

namespace XOS::TS::Solid::Detail {

/**
 * @brief A contact and its derivative in the extended support parameter domain.
 */
struct VariableRail {
    /* Current UV, derivative per unit march and inclusive parameter limits. */
    glm::dvec2 point_, rate_, low_, high_;

    /**
     * @brief Clips one signed trial against U and then V, retaining near-boundary endpoints.
     * @param step Signed step after any preceding chart.
     * @return Intersection parameter, zero at an outward boundary, or no usable intersection.
     */
    [[nodiscard]] std::optional<double> Clip(double step) const noexcept {
#if defined(__clang__)
#pragma clang fp contract(off)
#endif
        const double sign = step < 0. ? -1. : 1.;
        for (int i = 0; i < 2; ++i) {
            const auto same = [&](double edge) {
                return std::abs(edge - point_[i]) <=
                       1.e-12 * (1. + std::max(std::abs(edge), std::abs(point_[i])));
            };
            if ((same(low_[i]) && sign * rate_[i] < -1.e-10) ||
                (same(high_[i]) && sign * rate_[i] > 1.e-10)) {
                return 0.;
            }
        }

        /*
         * Recompute V after a U hit. The rounded endpoint difference in the
         * denominator is significant even when the derivative is constant.
         */
        for (int i = 0; i < 2; ++i) {
            const auto end = point_[i] + step * rate_[i];
            if (end < low_[i] - 1.e-10 || end > high_[i] + 1.e-10) {
                const auto edge   = end < low_[i] ? low_[i] : high_[i];
                const auto gap    = edge - point_[i];
                const auto travel = end - point_[i];
                if (std::abs(travel) < 1.e-12 * std::abs(gap)) {
                    return {};
                }
                step = step * gap / travel;
            }
        }
        return step;
    }

    /**
     * @brief Recovers the signed step at a solved boundary point on the first support.
     * @param step Original signed trial before clipping.
     * @param hit Accepted UV on the first support.
     * @return Parameter rescaled by the measured and predicted UV chord lengths.
     */
    [[nodiscard]] double Correct(double step, glm::dvec2 hit) const noexcept {
#if defined(__clang__)
#pragma clang fp contract(off)
#endif
        const auto predicted = point_ + step * rate_;
        const auto length    = glm::length(point_ - predicted);
        return step * (glm::length(point_ - hit) / (length < 1.e-12 ? 1. : length));
    }
};

/**
 * @brief Joint predictor result before radius initialization or boundary intersection.
 */
struct VariablePrediction {
    /* Clamped UV guesses are valid only when the step is not blocked. */
    std::array<glm::dvec2, 2> uv_{};
    /* Signed parameter, optional limiting support and terminal boundary flag. */
    double                  step_;
    std::optional<unsigned> support_;
    bool                    blocked_;
};

/**
 * @brief Clips the second support using the step retained on the first.
 * @param rails Current support coordinates, rates and bounds in solver order.
 * @param step Requested signed parameter change.
 * @return Both trial positions and boundary decision, absent for malformed inputs.
 */
[[nodiscard]] inline std::optional<VariablePrediction> PredictVariableStep(
    const std::array<VariableRail, 2>& rails,
    double                             step) noexcept {
#if defined(__clang__)
#pragma clang fp contract(off)
#endif
    if (!std::isfinite(step)) {
        return {};
    }
    VariablePrediction result{};
    result.step_ = step;
    for (unsigned j = 0; j < rails.size(); ++j) {
        const auto& rail = rails[j];
        for (int i = 0; i < 2; ++i) {
            if (!(rail.low_[i] <= rail.high_[i]) || !std::isfinite(rail.point_[i]) ||
                !std::isfinite(rail.rate_[i])) {
                return {};
            }
        }
        const auto clipped = rail.Clip(result.step_);
        if (!clipped || !std::isfinite(*clipped)) {
            return {};
        }
        const auto magnitude = std::abs(result.step_);
        if (std::abs(*clipped) < magnitude - 1.e-12 * magnitude || *clipped * result.step_ < 0.) {
            result.step_    = *clipped;
            result.support_ = j;
        }
    }
    result.blocked_ = std::abs(result.step_) <= 1.e-12 || result.step_ * step < 0.;
    if (!result.blocked_) {
        for (unsigned j = 0; j < rails.size(); ++j) {
            const auto& rail = rails[j];
            result.uv_[j] =
                glm::clamp(rail.point_ + result.step_ * rail.rate_, rail.low_, rail.high_);
        }
    }
    return result;
}

}

#endif
