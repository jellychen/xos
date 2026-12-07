/**
 * @file scroll-motion.cc
 * @brief Implements frame-driven wheel deceleration in logical pixels.
 */

#include "scroll-motion.h"

#include <algorithm>
#include <cmath>

namespace XOS::UI::Detail {
namespace {

/**
 * @brief Time for a coarse wheel step to settle.
 */
constexpr auto kDuration = std::chrono::milliseconds(160);

}

/**
 * @brief Record the damping preference and retire motion when disabled.
 * @param enabled True to animate discrete wheel input.
 */
void ScrollMotion::SetEnabled(bool enabled) noexcept {
    enabled_ = enabled;
    if (!enabled) {
        Cancel();
    }
}

/**
 * @brief Return the current damping preference.
 * @return True when damped motion is enabled.
 */
bool ScrollMotion::IsEnabled() const noexcept {
    return enabled_;
}

/**
 * @brief Leave the current scroll offset in place and discard pending travel.
 */
void ScrollMotion::Cancel() noexcept {
    start_.reset();
}

/**
 * @brief Carry the same pending travel across a layout correction.
 * @param delta Change to the position of the anchored row in logical pixels.
 */
void ScrollMotion::Translate(double delta) noexcept {
    if (start_) {
        origin_ += delta;
        target_ += delta;
    }
}

/**
 * @brief Combine same-direction steps and respond immediately to a reversal.
 * @param offset Current visible scroll offset.
 * @param delta New wheel distance.
 * @param limit Maximum scroll offset.
 * @param now New segment start time.
 * @return True if the step added or reversed motion.
 */
bool ScrollMotion::Queue(
    double offset, double delta, double limit, std::chrono::steady_clock::time_point now) noexcept {
    if (!enabled_ || !std::isfinite(delta) || delta == 0) {
        return false;
    }
    const auto pending = std::clamp(target_, 0.0, limit);
    const auto remaining = pending - offset;
    const auto from = start_ && remaining * delta > 0 ? pending : offset;
    const auto target = std::clamp(from + delta, 0.0, limit);
    if (target == from) {
        return false;
    }
    origin_ = offset;
    target_ = target;
    start_ = now;
    return true;
}

/**
 * @brief Sample a cubic ease-out at the elapsed display time.
 * @param now Animation sample time.
 * @param limit Maximum current scroll offset.
 * @return Current bounded position, or no value when inactive.
 */
std::optional<double> ScrollMotion::Advance(
    std::chrono::steady_clock::time_point now, double limit) noexcept {
    if (!start_) {
        return {};
    }
    const auto elapsed = std::chrono::duration<double>(now - *start_);
    const auto tail = 1.0 - std::clamp(elapsed / kDuration, 0.0, 1.0);
    if (tail == 0) {
        Cancel();
    }
    return std::clamp(std::lerp(origin_, target_, 1 - tail * tail * tail), 0.0, limit);
}

/**
 * @brief Report whether pending motion should be sampled again.
 * @return True while a damping segment is active.
 */
bool ScrollMotion::IsActive() const noexcept {
    return start_.has_value();
}

}
