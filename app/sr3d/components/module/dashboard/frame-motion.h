/**
 * @file frame-motion.h
 * @brief Interpolate framed views in units of the currently visible span.
 */

#ifndef APP_SR3D_COMPONENTS_MODULE_DASHBOARD_FRAME_MOTION_H
#define APP_SR3D_COMPONENTS_MODULE_DASHBOARD_FRAME_MOTION_H

#include "view-fit.h"

#include <algorithm>
#include <cmath>

namespace XOS::Sr3d::Detail {

/**
 * @brief Follow a smooth pan and zoom path between two pivots with the same orientation.
 */
class FrameMotion final {
public:

    /**
     * @brief Measure travel in viewport spans so small adjustments settle more quickly.
     * @param from Current visible pose, including any interrupted gesture.
     * @param to Final fitted pose.
     * @param fit World units per fitted unit.
     * @param frameSpan Short side of the fitted target plane for this lens.
     */
    FrameMotion(
        const OrbitPose& from,
        const OrbitPose& to,
        float            fit,
        float            frameSpan = kFrameSpan) noexcept
        : from_(from), to_(to) {
        const double span    = double(frameSpan) * fit;
        double       squared = 0;
        for (int i = 0; i < 3; ++i) {
            const double delta = (double(to.target_[i]) - from.target_[i]) / span;
            squared += delta * delta;
        }
        const double delta = double(to.radius_) - from.radius_;
        length_   = std::acosh(1 + (squared + delta * delta) / (2. * from.radius_ * to.radius_));
        duration_ = std::clamp(.16 + .045 * length_, .16, .34);
    }

    /** @brief Duration of one uninterrupted transition in seconds. */
    [[nodiscard]] double Duration() const noexcept {
        return duration_;
    }

    /**
     * @brief Sample the same path at any refresh rate, with exact endpoints.
     * @param seconds Elapsed display time since the request.
     * @return Camera with its original angles and interpolated target and distance.
     */
    [[nodiscard]] OrbitPose At(double seconds) const noexcept {
        if (seconds <= 0) {
            return from_;
        }
        if (seconds >= duration_ || length_ == 0) {
            return to_;
        }
        const double t        = seconds / duration_;
        const double progress = t * t * (3 - 2 * t);

        /*
         * Geodesic interpolation in (pivot, radius) with metric ds / radius.
         * Long pans pull back to show context. A pure zoom is logarithmic.
         */
        const double a    = std::sinh((1 - progress) * length_) / from_.radius_;
        const double b    = std::sinh(progress * length_) / to_.radius_;
        auto         pose = from_;
        pose.radius_      = std::min(OrbitPose::kMaxRadius, float(std::sinh(length_) / (a + b)));
        const double fraction = b / (a + b);
        for (int i = 0; i < 3; ++i) {
            pose.target_[i] =
                float(std::lerp(double(from_.target_[i]), double(to_.target_[i]), fraction));
        }
        return pose;
    }

private:

    OrbitPose from_;
    OrbitPose to_;
    double    length_;
    double    duration_;
};

}

#endif
