/**
 * @file easing.cc
 * @brief Evaluates CSS-style timing curves by solving their time axis.
 */

#include "easing.h"

#include <cmath>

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

}

/**
 * @brief Store validated timing-curve coordinates.
 * @param x1 First time coordinate.
 * @param y1 First progress coordinate.
 * @param x2 Second time coordinate.
 * @param y2 Second progress coordinate.
 */
Easing::Easing(double x1, double y1, double x2, double y2) noexcept
    : x1_(x1), y1_(y1), x2_(x2), y2_(y2) {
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
 * @brief Solve the monotonic time axis before computing the progress coordinate.
 * @param time Normalized elapsed time.
 * @return Eased progress.
 */
double Easing::Evaluate(double time) const noexcept {
    if (!(time > 0)) {
        return 0;
    }
    if (time >= 1) {
        return 1;
    }
    if (x1_ == y1_ && x2_ == y2_) {
        return time;
    }
    double low  = 0;
    double high = 1;
    for (int step = 0; step < 24; ++step) {
        const double middle = (low + high) * 0.5;
        if (Sample(middle, x1_, x2_) < time) {
            low = middle;
        } else {
            high = middle;
        }
    }
    return Sample((low + high) * 0.5, y1_, y2_);
}

}
