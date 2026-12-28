/**
 * @file handle-motion.h
 * @brief Accumulate a continuous drag when precision changes during pointer capture.
 */

#ifndef APP_SR3D_COMPONENTS_MODULE_DASHBOARD_HANDLE_MOTION_H
#define APP_SR3D_COMPONENTS_MODULE_DASHBOARD_HANDLE_MOTION_H

#include "components/nerion/core/vec2.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Track one captured transform or modeling handle in viewport coordinates.
 */
class HandleMotion final {
public:

    /**
     * @brief Begin a new gesture only after the handle accepts the press.
     * @param point Raw position in logical points.
     */
    void Start(Nerion::Vec2 point) noexcept {
        previous_ = target_ = point;
    }

    /** Rebase at the previous physical sample when a delayed limit arrives. */
    void Rebase(Nerion::Vec2 target) noexcept {
        target_ = target;
    }

    /**
     * @brief Apply precision only to the displacement since the previous sample.
     * @param point Raw position in logical points, including the release sample.
     * @param fine Whether Shift is held for this interval.
     * @return Effective position for the active control, continuous across modifier changes.
     */
    [[nodiscard]] Nerion::Vec2 Move(Nerion::Vec2 point, bool fine) noexcept {
        const float gain = fine ? .1f : 1.f;
        target_.x_ += (point.x_ - previous_.x_) * gain;
        target_.y_ += (point.y_ - previous_.y_) * gain;
        previous_ = point;
        return target_;
    }

private:

    /**
     * @brief Last physical sample and accumulated virtual pointer, both in logical points.
     */
    Nerion::Vec2 previous_{};
    Nerion::Vec2 target_{};
};

}

#endif
