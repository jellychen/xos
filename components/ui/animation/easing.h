/**
 * @file easing.h
 * @brief Exposes reusable CSS-style timing curves for view animation.
 */

#ifndef NXR_UI_VIEW_EASING_H
#define NXR_UI_VIEW_EASING_H

#include <optional>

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
     * @brief Evaluate the curve at normalized time.
     * @param time Normalized input, clamped to the duration.
     * @return Eased progress, which may overshoot for custom curves.
     */
    [[nodiscard]] double Evaluate(double time) const noexcept;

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
     * @brief First Bézier control point on the time axis.
     */
    double x1_ = 0;

    /**
     * @brief First Bézier control point on the progress axis.
     */
    double y1_ = 0;

    /**
     * @brief Second Bézier control point on the time axis.
     */
    double x2_ = 1;

    /**
     * @brief Second Bézier control point on the progress axis.
     */
    double y2_ = 1;
};

}

#endif
