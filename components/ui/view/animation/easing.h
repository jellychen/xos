/**
 * @file easing.h
 * @brief Exposes reusable cubic Bézier and damped spring timing curves.
 */

#ifndef NXR_UI_VIEW_ANIMATION_EASING_H
#define NXR_UI_VIEW_ANIMATION_EASING_H

#include <array>
#include <optional>
#include <variant>

namespace XOS::UI {

/**
 * @brief Maps a normalized time to an interpolated animation progress value.
 */
class Easing final {
public:

    /**
     * @brief Build a linear curve.
     */
    Easing() noexcept = default;

    /**
     * @brief Construct the CSS ease curve.
     * @return A slow start and finish with stronger acceleration in the middle.
     */
    [[nodiscard]] static Easing Ease() noexcept;

    /**
     * @brief Construct the CSS ease-in curve.
     * @return A curve that accelerates from its starting value.
     */
    [[nodiscard]] static Easing EaseIn() noexcept;

    /**
     * @brief Construct the CSS ease-out curve.
     * @return A curve that decelerates toward its ending value.
     */
    [[nodiscard]] static Easing EaseOut() noexcept;

    /**
     * @brief Construct the CSS ease-in-out curve.
     * @return A balanced acceleration and deceleration curve.
     */
    [[nodiscard]] static Easing EaseInOut() noexcept;

    /**
     * @brief Construct a cubic Bézier easing with monotonic time and optional overshoot.
     * @param x1 Time coordinate of the first control point in the range zero to one.
     * @param y1 Finite output coordinate of the first control point.
     * @param x2 Time coordinate of the second control point in the range zero to one.
     * @param y2 Finite output coordinate of the second control point.
     * @return A valid easing or no value if the control points are invalid.
     */
    [[nodiscard]] static std::optional<Easing>
    CubicBezier(double x1, double y1, double x2, double y2) noexcept;

    /**
     * @brief Build a damped spring that starts and settles with zero velocity.
     * @param dampingRatio Damping from 0.1 to 1, with 1 selecting critical damping.
     * @param naturalCycles Undamped periods across the selected duration, from 1 to 8.
     * @return Spring curve, or no value when either parameter is outside its range.
     */
    [[nodiscard]] static std::optional<Easing> Spring(
        double dampingRatio,
        double naturalCycles) noexcept;

    /**
     * @brief Build a spring with a fast response and a small overshoot for interaction feedback.
     * @return Prepared spring suitable for short state transitions.
     */
    [[nodiscard]] static Easing InteractiveSpring() noexcept;

    /**
     * @brief Determine whether the curve accepts an incoming velocity.
     * @return True for damped springs.
     */
    [[nodiscard]] bool IsSpring() const noexcept;

    /**
     * @brief Evaluate the curve at normalized time.
     * @param time Normalized input, clamped to the duration.
     * @return Eased progress, which may overshoot for custom curves.
     */
    [[nodiscard]] double Evaluate(double time) const noexcept;

    /**
     * @brief Evaluate progress and optionally sample how much incoming spring velocity to add.
     * @param time Normalized input, clamped to the duration.
     * @param velocityWeight Receives the multiplier for velocity per normalized duration, or null.
     *                       Bézier curves write zero.
     * @return Eased progress, which may overshoot.
     */
    [[nodiscard]] double Evaluate(double time, double* velocityWeight) const noexcept;

private:

    /**
     * @brief Construct a validated curve from control coordinates.
     * @param x1 First control point's time coordinate.
     * @param y1 First control point's progress coordinate.
     * @param x2 Second control point's time coordinate.
     * @param y2 Second control point's progress coordinate.
     */
    Easing(double x1, double y1, double x2, double y2) noexcept;

    /**
     * @brief Coefficients of a unit-step response and its finite-duration correction.
     */
    struct DampedSpring {
        /**
         * @brief Exponential decay per unit of normalized time.
         */
        double decay_;

        /**
         * @brief Damped angular frequency, zero for critical damping.
         */
        double frequency_;

        /**
         * @brief Distance remaining at the end of the uncorrected response.
         */
        double endpoint_offset_;

        /**
         * @brief Velocity at the end of the uncorrected response.
         */
        double endpoint_velocity_;
    };

    /**
     * @brief Bézier control points in x1, y1, x2, y2 order, or prepared spring coefficients.
     */
    std::variant<std::array<double, 4>, DampedSpring> curve_ = std::array{0.0, 0.0, 1.0, 1.0};
};

}

#endif
