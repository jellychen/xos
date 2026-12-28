/**
 * @file orbit-motion.h
 * @brief Smooth unwrapped pointer displacements independently of display frequency.
 */

#ifndef APP_SR3D_COMPONENTS_MODULE_DASHBOARD_ORBIT_MOTION_H
#define APP_SR3D_COMPONENTS_MODULE_DASHBOARD_ORBIT_MOTION_H

#include "app/sr3d/event/camera.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace XOS::Sr3d::Detail {

/**
 * @brief Close 95 percent of a wheel step in about 115 ms.
 * @param seconds Elapsed display time since the previous sample.
 * @return Exponential interpolation weight, independent of refresh rate.
 */
[[nodiscard]] inline double CameraWeight(double seconds) noexcept {
    return -std::expm1(-std::max(0., seconds) / .038);
}

/**
 * @brief Filter displacement before converting it to a periodic spherical pose.
 */
class OrbitMotion final {
public:

    /**
     * @brief Replace the goal without restarting the frame clock.
     * @param dx Horizontal displacement in full turns.
     * @param dy Vertical displacement in half turns.
     */
    void Aim(float dx, float dy) noexcept {
        if (std::isfinite(dx) && std::isfinite(dy)) {
            goal_ = {dx, dy};
        }
    }

    /**
     * @brief Integrate exponential decay and stop at the exact requested angles.
     * @param seconds Time since the previous display sample.
     * @return Current unwrapped displacement from pointer down.
     */
    [[nodiscard]] std::array<float, 2> Advance(double seconds) noexcept {
        /*
         * Use a shorter time constant for direct manipulation. Snap only when
         * the remaining rotation is smaller than a fraction of a screen pixel.
         */
        constexpr float kTolerance = .015f;
        const double    weight     = -std::expm1(-std::max(0., seconds) / .022);
        for (int i = 0; i < 2; ++i) {
            const double step    = std::lerp(current_[i], goal_[i], weight);
            const float  degrees = i == 0 ? 360.f : 180.f;
            current_[i] = std::abs(goal_[i] - step) * degrees < kTolerance ? goal_[i] : step;
        }
        return {static_cast<float>(current_[0]), static_cast<float>(current_[1])};
    }

    /**
     * @brief Retire the display callback when no pending motion remains.
     * @return True when the filtered position has reached the pointer.
     */
    [[nodiscard]] bool Settled() const noexcept {
        return current_ == goal_;
    }

private:

    /**
     * @brief Signed, unbounded offsets for one captured gesture.
     */
    std::array<double, 2> current_{};
    std::array<double, 2> goal_{};
};

/**
 * @brief Accumulate wheel input in the camera's logarithmic zoom range.
 */
class ZoomMotion final {
public:

    /**
     * @brief Start a wheel burst from the displayed camera position.
     * @param zoom Normalized slider value, increasing toward the target.
     */
    explicit ZoomMotion(float zoom = .5f) noexcept
        : current_(std::log(double(OrbitPose::RadiusAtZoom(zoom)))), goal_(current_) {
    }

    /**
     * @brief Preserve proportional wheel steps and respond immediately to reversal.
     * @param distance Signed logical scroll distance.
     */
    void Scroll(double distance) noexcept {
        if (!std::isfinite(distance) || distance == 0) {
            return;
        }
        /*
         * Accumulate in log distance, independent of the different slider spans.
         * Reversing cancels inertia without accumulating overscroll at either end.
         */
        const double delta = std::clamp(distance / 320., -.5, .5);
        if ((goal_ - current_) * delta < 0) {
            goal_ = current_;
        }
        goal_ = std::clamp(
            goal_ + delta,
            std::log(double(OrbitPose::kMinRadius)),
            std::log(double(OrbitPose::kMaxRadius)));
    }

    /**
     * @brief Integrate one display interval and snap only a subpixel residual.
     * @param seconds Time since the previous frame.
     * @return Current normalized camera zoom.
     */
    [[nodiscard]] float Advance(double seconds) noexcept {
        current_ = std::lerp(current_, goal_, CameraWeight(seconds));
        if (std::abs(goal_ - current_) < .0002) {
            current_ = goal_;
        }
        OrbitPose pose;
        pose.radius_ = static_cast<float>(std::exp(current_));
        return pose.Zoom();
    }

    /**
     * @brief Check whether the final distance was reached.
     * @return True when no additional frames are needed.
     */
    [[nodiscard]] bool Settled() const noexcept {
        return current_ == goal_;
    }

private:

    /**
     * @brief Visible and accumulated logarithms of the fitted distance ratio.
     */
    double current_;
    double goal_;
};

}

#endif
