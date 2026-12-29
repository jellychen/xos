/**
 * @file easing.cc
 * @brief Evaluates cubic Bézier timing and closed-form damped spring responses.
 */

#include "easing.h"

#include <cmath>
#include <numbers>

namespace XOS::UI {
namespace {

/**
 * @brief Evaluate one axis of a cubic Bézier from zero to one.
 * @param t Curve parameter.
 * @param first First control point coordinate.
 * @param second Second control point coordinate.
 * @return Interpolated coordinate.
 */
double Sample(double t, double first, double second) noexcept {
    const double remaining = 1 - t;
    return 3 * remaining * remaining * t * first + 3 * remaining * t * t * second + t * t * t;
}

/**
 * @brief Evaluate sin(frequency * time) divided by frequency, including its zero limit.
 * @param frequency Nonnegative damped angular frequency.
 * @param time Normalized sample time.
 * @return Sine contribution to the unit-step response.
 */
double SineOverFrequency(double frequency, double time) noexcept {
    return frequency != 0 ? std::sin(frequency * time) / frequency : time;
}
}

/**
 * @brief Store validated timing-curve coordinates.
 * @param x1 First time coordinate.
 * @param y1 First progress coordinate.
 * @param x2 Second time coordinate.
 * @param y2 Second progress coordinate.
 */
Easing::Easing(double x1, double y1, double x2, double y2) noexcept
    : curve_(std::array{x1, y1, x2, y2}) {
}

/**
 * @brief Return the CSS ease preset.
 * @return Standard ease curve.
 */
Easing Easing::Ease() noexcept {
    return Easing(0.25, 0.1, 0.25, 1);
}

/**
 * @brief Return the CSS ease-in preset.
 * @return Accelerating curve.
 */
Easing Easing::EaseIn() noexcept {
    return Easing(0.42, 0, 1, 1);
}

/**
 * @brief Return the CSS ease-out preset.
 * @return Decelerating curve.
 */
Easing Easing::EaseOut() noexcept {
    return Easing(0, 0, 0.58, 1);
}

/**
 * @brief Return the CSS ease-in-out preset.
 * @return Symmetric ease curve.
 */
Easing Easing::EaseInOut() noexcept {
    return Easing(0.42, 0, 0.58, 1);
}

/**
 * @brief Validate the time-axis control points and the finite output values.
 * @param x1 First time coordinate.
 * @param y1 First progress coordinate.
 * @param x2 Second time coordinate.
 * @param y2 Second progress coordinate.
 * @return Valid easing or no value on invalid input.
 */
std::optional<Easing> Easing::CubicBezier(double x1, double y1, double x2, double y2) noexcept {
    if (!(x1 >= 0 && x1 <= 1 && x2 >= 0 && x2 <= 1) || !std::isfinite(y1) || !std::isfinite(y2)) {
        return {};
    }
    return Easing(x1, y1, x2, y2);
}

/**
 * @brief Prepare a damped unit-step response with a smooth finite endpoint.
 * @param dampingRatio Ratio between the actual and critical damping.
 * @param naturalCycles Undamped periods across the animation duration.
 * @return Prepared spring, or no value when its parameters are outside the supported range.
 */
std::optional<Easing> Easing::Spring(double dampingRatio, double naturalCycles) noexcept {
    if (!(dampingRatio >= .1 && dampingRatio <= 1 && naturalCycles >= 1 && naturalCycles <= 8)) {
        return {};
    }
    const auto natural   = 2 * std::numbers::pi * naturalCycles;
    const auto decay     = natural * dampingRatio;
    const auto frequency = natural * std::sqrt((1 - dampingRatio) * (1 + dampingRatio));
    const auto envelope  = std::exp(-decay);
    const auto sine      = SineOverFrequency(frequency, 1);
    Easing     easing;
    easing.curve_ = DampedSpring{
        decay,
        frequency,
        envelope * (std::cos(frequency) + decay * sine),
        envelope * natural * natural * sine};
    return easing;
}

/**
 * @brief Prepare a quick, lightly overshooting interaction spring.
 * @return A spring using fixed damping and period parameters.
 */
Easing Easing::InteractiveSpring() noexcept {
    return *Spring(.78, 2.1);
}

/**
 * @brief Determine whether initial velocity contributes to the curve.
 * @return True for a damped spring.
 */
bool Easing::IsSpring() const noexcept {
    return std::holds_alternative<DampedSpring>(curve_);
}

/**
 * @brief Solve the monotonic time axis before computing the progress coordinate.
 * @param time Normalized elapsed time.
 * @return Eased progress.
 */
double Easing::Evaluate(double time) const noexcept {
    return Evaluate(time, nullptr);
}

/**
 * @brief Solve the timing curve and, for springs, the contribution of the initial velocity.
 * @param time Normalized elapsed time.
 * @param velocityWeight Optional destination for the initial velocity multiplier.
 * @return Eased progress.
 */
double Easing::Evaluate(double time, double* velocityWeight) const noexcept {
    if (velocityWeight) {
        *velocityWeight = 0;
    }
    if (!(time > 0)) {
        return 0;
    }
    if (time >= 1) {
        return 1;
    }
    if (const auto* spring = std::get_if<DampedSpring>(&curve_)) {
        const auto frequency = spring->frequency_;
        const auto decay     = spring->decay_;
        const auto envelope  = std::exp(-decay * time);
        const auto sine      = SineOverFrequency(frequency, time);
        const auto residual  = envelope * (std::cos(frequency * time) + decay * sine);

        /*
         * A cubic Hermite correction preserves rest at the start and removes the remaining
         * position and velocity at the destination, without a frame-rate-dependent integrator.
         */
        if (velocityWeight) {
            const auto impulseEnd =
                spring->endpoint_velocity_ / (decay * decay + frequency * frequency);
            const auto slopeEnd = spring->endpoint_offset_ - 2 * decay * impulseEnd;
            *velocityWeight     = envelope * sine -
                              time * time * ((3 - 2 * time) * impulseEnd + (time - 1) * slopeEnd);
        }
        return 1 - residual +
               time * time *
                   ((3 - 2 * time) * spring->endpoint_offset_ +
                    (1 - time) * spring->endpoint_velocity_);
    }
    const auto& [x1, y1, x2, y2] = std::get<std::array<double, 4>>(curve_);
    if (x1 == y1 && x2 == y2) {
        return time;
    }
    double low  = 0;
    double high = 1;
    for (int step = 0; step < 24; ++step) {
        const double middle = (low + high) * 0.5;
        if (Sample(middle, x1, x2) < time) {
            low = middle;
        } else {
            high = middle;
        }
    }
    return Sample((low + high) * 0.5, y1, y2);
}

}
