/**
 * @file dial.h
 * @brief Continuous angular input shared by the viewport and object-space replay.
 */
#ifndef TS_SCULPTER_STROKE_DIAL_H
#define TS_SCULPTER_STROKE_DIAL_H

#include <cmath>
#include <numbers>
#include <optional>

namespace XOS::TS::Sculpter {

/** @brief One anchored twist, measured counterclockwise in the view plane. */
class Dial {
public:

    /**
     * @brief Establish a direction outside the dead zone and unwrap subsequent turns.
     * @param x Horizontal displacement from the initial contact, positive right.
     * @param y Vertical displacement from the initial contact, positive up.
     * @param threshold Radius below which the direction is too noisy to measure.
     * @return Accumulated radians, including complete turns.
     */
    double Move(double x, double y, double threshold) noexcept {
        if (std::isfinite(x) && std::isfinite(y) && x * x + y * y > threshold * threshold) {
            constexpr double turn      = 2. * std::numbers::pi;
            const double     direction = std::atan2(y, x);
            if (!start_) {
                start_ = direction;
            }
            const double relative = std::remainder(direction - *start_, turn);
            // Select the nearest full turn without integrating tiny cursor errors.
            sweep_ = relative + turn * std::round((sweep_ - relative) / turn);
        }
        return sweep_;
    }

    /** @brief Original handle direction, absent until the first deliberate movement. */
    [[nodiscard]] std::optional<double> Start() const noexcept {
        return start_;
    }

    /** @brief Current sweep before brush strength and falloff. */
    [[nodiscard]] double Sweep() const noexcept {
        return sweep_;
    }

    bool operator==(const Dial&) const = default;

private:

    std::optional<double> start_;
    double                sweep_ = 0.;
};
}
#endif
