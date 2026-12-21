/**
 * @file local-extremum.h
 * @brief Solves bounded point-to-curve extrema with the scalar Newton and bracketing rules.
 * @details C++20 adaptation of NVIDIA USD BRep v1.0.1 SMLib. See solid/NOTICE.
 */

#ifndef TS_SOLID_CURVE_LOCAL_EXTREMUM_H
#define TS_SOLID_CURVE_LOCAL_EXTREMUM_H

#include "closest.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid::Detail {

/**
 * @brief One native parameter with the scaled distance derivative and its slope.
 */
struct ExtremumStep {
    /**
     * @brief Native coordinate, residual and Newton denominator.
     */
    double parameter_, residual_, slope_;

    /**
     * @brief True when the gap or angular test is already satisfied.
     */
    bool solved_;
};

/**
 * @brief Holds one nonperiodic SmLocalSolve1d search, borrowing the evaluator for this call.
 * @details The evaluator returns a Cartesian jet at the requested one-sided limit.
 */
template <class Evaluator, class Degenerate, bool Invert = false>
class CurveExtremum {
public:

    /**
     * @brief Binds the search constraints and callbacks without allocating a solver object.
     * @param range Ordered parameter bounds.
     * @param target Test point in model units.
     * @param mode Requested local operation.
     * @param evaluate Borrowed jet evaluator.
     * @param degenerate Borrowed point-size test for singular tangents.
     */
    CurveExtremum(
        glm::dvec2        range,
        glm::dvec3        target,
        CurveExtremumMode mode,
        const Evaluator&  evaluate,
        const Degenerate& degenerate) noexcept
        : range_(range),
          target_(target),
          mode_(mode),
          evaluate_(evaluate),
          degenerate_(degenerate) {
    }

    /**
     * @brief Starts the bounded iteration and resolves any sign bracket on termination.
     * @param seed Initial native parameter, clamped before the first evaluation.
     * @return Local parameter, including boundary solutions except in normal mode.
     */
    [[nodiscard]] std::optional<double> Solve(double seed) noexcept {
        const double width   = range_.y - range_.x;
        const double guess   = std::clamp(seed, range_.x, range_.y);
        auto         current = Sample(guess);
        if (!current) {
            /*
             * SMLib retries a singular initial evaluation once, changing sides at the upper bound.
             */
            const double offset = width / 1000.;
            current = Sample(guess + offset <= range_.y ? guess + offset : guess - offset);
            if (!current) {
                return {};
            }
        }

        /*
         * Track only the eight most recent displacements. The alternating sums
         * use physical slot order even after the circular buffer wraps.
         */
        std::array<double, 8> history{};
        unsigned              count = 0, stale = 0;
        int                   hits   = 0;
        const double          limit  = width * .08 + kZero;
        double                factor = 1., best = std::abs(current->residual_);
        auto                  previous = *current;
        for (unsigned i = 0; i < 100; ++i) {
            const double f = current->residual_;
            if (current->solved_ || std::abs(f) < kDesired) {
                return current->parameter_;
            }
            if (f < 0. && (!lower_ || f > lower_->residual_)) {
                lower_ = current;
            }
            if (f > 0. && (!upper_ || f < upper_->residual_)) {
                upper_ = current;
            }
            if (count >= 6 && Oscillating(history)) {
                return ResolveCycle(guess, previous, *current);
            }

            /*
             * The same signed step cap applies in both directions. Reduce the
             * step and repeat the last twenty iterations near the iteration limit.
             */
            double slope = current->slope_;
            if (std::abs(slope) <= kZero) {
                slope = slope < 0. ? -1. : 1.;
            }
            double step = -f / slope;
            if (std::abs(step) > limit) {
                step = std::copysign(.99 * limit, step);
            }
            if (i == 99) {
                factor *= .5;
                if (factor > .0001) {
                    i -= 20;
                }
            }
            step *= factor;
            double    next = current->parameter_ + step;
            const int side = (next > range_.y) - (next < range_.x);
            hits           = hits * side > 0 ? hits + side : side;
            next           = std::clamp(next, range_.x, range_.y);
            if (std::abs(hits) > 2) {
                break;
            }

            history[count++ % history.size()] = current->parameter_ - previous.parameter_;
            previous                          = *current;
            current                           = Sample(next);
            if (!current) {
                return {};
            }
            const double value = std::abs(current->residual_);
            if (current->solved_ || value < kDesired) {
                return next;
            }
            if (value >= best) {
                if (++stale >= 4 && value < kAccept) {
                    break;
                }
            } else {
                stale = 0;
                best  = value;
            }

            /*
             * A same-sign step that moves away from zero can abandon Newton
             * once there is a bracket. A stationary step has its own acceptance test.
             */
            if (value >= std::abs(f) && current->residual_ * f > 0.) {
                if (current->residual_ != f && next != previous.parameter_ && lower_ && upper_) {
                    break;
                }
                if (std::abs(step) < kZero) {
                    return value < kAccept ? std::optional(next) : std::nullopt;
                }
            }
        }
        if (lower_ && upper_) {
            if (const auto bracket = Bisect(20)) {
                current = bracket;
            }
        }
        if (std::abs(current->residual_) < kAccept ||
            (std::abs(hits) > 2 && mode_ != CurveExtremumMode::Normal)) {
            return current->parameter_;
        }
        return {};
    }

private:

    /**
     * @brief Desired residual and acceptable residual on stalled iterations.
     */
    static constexpr double kZero = 1.e-12, kAccept = Invert ? 1.e-6 : 1.e-8;
    static constexpr double kDesired = Invert ? 1.e-24 : kZero;

    /**
     * @brief Active interval, fixed query, operation and borrowed geometry access.
     */
    glm::dvec2        range_;
    glm::dvec3        target_;
    CurveExtremumMode mode_;
    const Evaluator&  evaluate_;
    const Degenerate& degenerate_;

    /**
     * @brief Initial tangent scale and best samples by residual sign, independent of parameter
     * order.
     */
    double                      scale_ = 0.;
    std::optional<ExtremumStep> lower_, upper_;

    /**
     * @brief Evaluates SmFindPCExtremaEFO with its fixed first-jet scaling.
     * @param t Native parameter.
     * @return Residual and slope or no value at an unresolved singularity.
     */
    [[nodiscard]] std::optional<ExtremumStep> Sample(double t) noexcept {
        const auto jet = evaluate_(t, t >= (range_.x + range_.y) / 2.);
        if (!jet) {
            return {};
        }
        auto [point, tangent, second] = *jet;
        auto gap                      = point - target_;
        if constexpr (Invert) {
            if (glm::dot(tangent, tangent) < kZero) {
                return {};
            }
            return ExtremumStep{t, glm::dot(gap, gap), glm::dot(gap, tangent), false};
        }
        if (scale_ == 0.) {
            /*
             * Repeated division on the first evaluation fixes the order of rounding.
             * Later evaluations divide once by the accumulated scale.
             */
            scale_ = 1.;
            while (glm::dot(tangent, tangent) > 1.e4) {
                scale_ *= 10.;
                if (!std::isfinite(scale_)) {
                    return {};
                }
                gap /= 10.;
                tangent /= 10.;
                second /= 10.;
            }
        } else if (scale_ > 1.) {
            gap /= scale_;
            tangent /= scale_;
            second /= scale_;
        }
        const double square = glm::dot(tangent, tangent);
        if (square < 1.e-24) {
            if (degenerate_()) {
                return ExtremumStep{t, 0., 0., true};
            }
            return {};
        }
        const double distance = glm::dot(gap, gap), f = glm::dot(gap, tangent);
        double       slope = square + std::max(glm::dot(gap, second), -.95 * square);
        if (!std::isfinite(f) || !std::isfinite(slope)) {
            return {};
        }
        if (mode_ == CurveExtremumMode::Maximum) {
            slope = -slope;
        }
        if (distance < 1.e-24 && mode_ == CurveExtremumMode::Maximum) {
            return {};
        }
        const bool solved = distance < 1.e-24 || f * f / (distance * square) < 1.e-24;
        return ExtremumStep{t, f, slope, solved};
    }

    /**
     * @brief Tests for a two-step cycle using the alternating displacement sums.
     * @param history Eight physical slots with unused entries initialized to zero.
     * @return True if opposing sums cancel to within one percent.
     */
    [[nodiscard]] static bool Oscillating(const std::array<double, 8>& history) noexcept {
        double even = 0., odd = 0.;
        for (unsigned j = 0; j < 8; j += 2) {
            even += history[j];
            odd += history[j + 1];
        }
        return std::abs(even + odd) < (std::abs(even) + std::abs(odd)) / 100.;
    }

    /**
     * @brief Applies the bounded secant fractions used by SolveByBisection.
     * @param levels Remaining subdivisions.
     * @return Best bracket value or no value on failed evaluation.
     */
    [[nodiscard]] std::optional<ExtremumStep> Bisect(unsigned levels) noexcept {
        auto a = *lower_, b = *upper_;
        while (levels--) {
            const double f     = std::clamp(-a.residual_ / (b.residual_ - a.residual_), .15, .85);
            const double t     = a.parameter_ + f * (b.parameter_ - a.parameter_);
            const double noise = 1.e-24 * std::abs(t);
            if (std::abs(t - b.parameter_) < noise || std::abs(t - a.parameter_) < noise) {
                if (std::abs(a.residual_) < std::abs(b.residual_)) {
                    return a;
                }
                if (std::abs(b.residual_) < std::abs(a.residual_)) {
                    return b;
                }
                return ExtremumStep{
                    (a.parameter_ + b.parameter_) / 2.,
                    (a.residual_ + b.residual_) / 2.,
                    0.,
                    false};
            }
            const auto probe = Sample(t);
            if (!probe || probe->solved_ || probe->residual_ == 0.) {
                return probe;
            }
            (probe->residual_ > 0. ? b : a) = *probe;
        }
        return a.residual_ + b.residual_ >= 0. ? a : b;
    }

    /**
     * @brief Searches for a missing bracket before resolving a two-step cycle.
     * @param guess Clamped initial parameter.
     * @param previous Previous Newton sample.
     * @param current Latest Newton sample.
     * @return Bounded answer or no value for unresolved oscillation.
     */
    [[nodiscard]] std::optional<double>
    ResolveCycle(double guess, const ExtremumStep& previous, const ExtremumStep& current) noexcept {
        const double a = previous.parameter_, b = current.parameter_, mid = .5 * (a + b);
        auto         best = Sample(mid);
        if (!best) {
            return {};
        }
        if (!lower_ || !upper_) {
            /*
             * Probe in reference order and retain the nearer old bracket when available.
             */
            constexpr std::array kFractions{.25, .75, .13, .38, .82, .87, .01, .99};
            for (double fraction : kFractions) {
                const double t     = a + fraction * (b - a);
                const auto   probe = Sample(t);
                if (!probe) {
                    continue;
                }
                if (std::abs(probe->residual_) < std::abs(best->residual_)) {
                    best = probe;
                }
                if (probe->residual_ * current.residual_ > 0.) {
                    continue;
                }

                const auto& other = (guess < t ? b < a : b > a) ? current : previous;
                auto        low   = probe->residual_ > 0. ? other : *probe;
                auto        high  = probe->residual_ > 0. ? *probe : other;
                if (lower_ && std::abs(lower_->parameter_ - high.parameter_) <
                                  std::abs(low.parameter_ - high.parameter_)) {
                    low = *lower_;
                }
                if (upper_ && std::abs(upper_->parameter_ - low.parameter_) <
                                  std::abs(high.parameter_ - low.parameter_)) {
                    high = *upper_;
                }
                lower_ = low;
                upper_ = high;
                break;
            }
        }
        if (lower_ && upper_) {
            if (const auto probe = Bisect(40)) {
                return probe->parameter_;
            }
        }
        const double t =
            std::abs(best->residual_) < std::abs(current.residual_) ? best->parameter_ : mid;
        const auto final = Sample(t);
        if (final && (final->solved_ || std::abs(final->residual_) <= kAccept)) {
            return t;
        }
        return {};
    }
};
}

#endif
