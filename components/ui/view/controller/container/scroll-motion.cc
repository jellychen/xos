/**
 * @file scroll-motion.cc
 * @brief Implements frame-driven wheel deceleration in logical pixels.
 */

#include "scroll-motion.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace XOS::UI::Detail {
namespace {

/**
 * @brief Time for a coarse wheel step to settle.
 */
constexpr auto kWheelDuration = std::chrono::milliseconds(160);

/**
 * @brief Maximum elapsed time for a velocity sample to influence a release.
 */
constexpr std::uint32_t kFingerTimeout = 80;

/**
 * @brief Lowest release speed that starts inertia, in logical pixels per millisecond.
 */
constexpr double kMinimumFlingSpeed = 0.08;

/**
 * @brief Exponential time constant for client-managed finger momentum, in milliseconds.
 */
constexpr double kFlingTimeConstant = 180;

/**
 * @brief Maximum traversal time before the remaining motion drops below display precision.
 */
constexpr auto kFlingDuration = std::chrono::milliseconds(600);

/**
 * @brief Freshness window that tolerates normal touch report intervals without slowing release.
 */
constexpr std::uint32_t kReleaseGrace = 24;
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
    native_target_.reset();
    finger_time_.reset();
    finger_velocity_ = 0;
    wheel_segment_   = false;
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
    if (native_target_) {
        *native_target_ += delta;
    }
}

/**
 * @brief Combine same-direction steps and respond immediately to a reversal.
 * @param offset Current visible scroll offset.
 * @param delta New wheel distance.
 * @param limit Maximum scroll offset.
 * @param now New segment start time.
 * @return True if the step changed motion or the viewport is already moving in its direction.
 */
bool ScrollMotion::Queue(
    double                                offset,
    double                                delta,
    double                                limit,
    std::chrono::steady_clock::time_point now) noexcept {
    if (!enabled_ || !std::isfinite(delta) || delta == 0) {
        return false;
    }
    native_target_.reset();
    offset               = std::clamp(offset, 0.0, limit);
    const auto pending   = std::clamp(target_, 0.0, limit);
    const auto direction = start_ ? (pending - offset) * delta : 0.0;
    const bool extending = wheel_segment_ && direction > 0;
    const auto from      = extending ? pending : offset;
    const auto target    = std::clamp(from + delta, 0.0, limit);
    if (target == from) {
        if (direction < 0) {
            /*
             * Reverse input can arrive before the first frame has moved away from the edge.
             */
            Cancel();
            return true;
        }

        /*
         * Keep the wheel in this viewport until it has actually reached the edge.
         */
        return extending;
    }

    /*
     * Sample at input time. Using the last painted offset here can rewind part of a frame.
     */
    const auto progress   = extending ? GetProgress(now) : 0.0;
    const auto origin     = extending ? std::clamp(SamplePosition(progress), 0.0, limit) : offset;
    const auto slopeLimit = 3.0 * (target - origin);

    /*
     * Keep the incoming velocity on a same-direction step while bounding it to avoid overshoot.
     */
    initial_slope_ =
        extending ? std::clamp(
                        SampleSlope(progress), std::min(0.0, slopeLimit), std::max(0.0, slopeLimit))
                  : slopeLimit;
    origin_        = origin;
    target_        = target;
    start_         = now;
    duration_      = kWheelDuration;
    wheel_segment_ = true;
    return true;
}

/**
 * @brief Keep contact deltas immediate and reserve animation for wheel steps and release.
 * @param event Local pointer scroll event.
 * @param offset Displayed scroll position.
 * @param limit Current scroll limit.
 * @param paced Whether native display frames can drive motion.
 * @param now Current UI clock time.
 * @param viewportExtent Current visible viewport height in logical pixels.
 * @return Displayed position when handled, or no value when it should propagate.
 */
std::optional<double> ScrollMotion::Handle(
    const PointerEvent&                   event,
    double                                offset,
    double                                limit,
    bool                                  paced,
    std::chrono::steady_clock::time_point now,
    double                                viewportExtent) noexcept {
    using Source      = PointerEvent::ScrollSource;
    const auto source = event.scroll_source_;
    if (source != Source::MOMENTUM) {
        native_target_.reset();
    }
    if (source == Source::FINGER_END) {
        if (!enabled_ || !paced) {
            Cancel();
        } else if (StartFling(offset, limit, event.scroll_time_ms_, now)) {
            return offset;
        }
        return {};
    }
    const auto distance = event.ResolveScrollDistance(event.scroll_y_, viewportExtent);
    if (!std::isfinite(event.scroll_y_) || !std::isfinite(distance)) {
        return {};
    }
    if (source == Source::MOMENTUM && enabled_ && paced) {
        const auto pending = std::clamp(native_target_.value_or(offset), 0.0, limit);
        const auto next    = std::clamp(pending + distance, 0.0, limit);
        if (next == pending) {
            return native_target_ ? std::optional(offset) : std::nullopt;
        }
        Cancel();
        native_target_ = next;
        return offset;
    }
    const auto target = std::clamp(offset + distance, 0.0, limit);
    const bool wheel  = source == Source::WHEEL || source == Source::WHEEL_FRACTION;
    if (source == Source::FINGER && enabled_ && paced) {
        if (distance == 0) {
            /*
             * A separate horizontal packet must not erase the vertical contact velocity.
             */
            return {};
        }
        if (event.scroll_begin_) {
            Cancel();
        }
        TrackFinger(target - offset, event.scroll_time_ms_);
    } else if (wheel && enabled_ && paced) {
        finger_time_.reset();
        finger_velocity_ = 0;
        if (Queue(offset, distance, limit, now)) {
            return offset;
        }
        return {};
    } else if (target != offset) {
        Cancel();
    }
    if (target == offset) {
        return {};
    }
    return source == Source::MOMENTUM && !enabled_ ? offset : target;
}

/**
 * @brief Filter the speed of deltas applied while the fingers remain on the device.
 * @param distance Bounded movement in logical pixels.
 * @param time Device timestamp in wrapping milliseconds.
 */
void ScrollMotion::TrackFinger(double distance, std::uint32_t time) noexcept {
    start_.reset();
    wheel_segment_ = false;
    if (distance == 0) {
        finger_time_.reset();
        finger_velocity_ = 0;
        return;
    }
    const auto elapsed = time - finger_time_.value_or(time);
    if (elapsed > 0 && elapsed <= kFingerTimeout) {
        const auto speed = std::clamp(distance / elapsed, -4.0, 4.0);
        finger_velocity_ = speed * finger_velocity_ > 0
                               ? std::lerp(finger_velocity_, speed, std::min(1.0, elapsed / 40.0))
                               : speed;
    } else if (elapsed > kFingerTimeout || distance * finger_velocity_ < 0) {
        finger_velocity_ = 0;
    }
    finger_time_ = time;
}

/**
 * @brief Transfer recent contact velocity to a bounded exponential glide.
 * @param offset Displayed position before the release.
 * @param limit Maximum scroll position.
 * @param time Device timestamp in wrapping milliseconds.
 * @param now Animation start time.
 * @return True when a post-release movement was queued.
 */
bool ScrollMotion::StartFling(
    double                                offset,
    double                                limit,
    std::uint32_t                         time,
    std::chrono::steady_clock::time_point now) noexcept {
    const auto age       = time - finger_time_.value_or(time - kFingerTimeout);
    const auto freshness = std::clamp(
        (static_cast<double>(kFingerTimeout) - age) / (kFingerTimeout - kReleaseGrace), 0.0, 1.0);
    const auto speed = finger_velocity_ * freshness;
    finger_time_.reset();
    finger_velocity_ = 0;
    if (std::abs(speed) < kMinimumFlingSpeed) {
        return false;
    }
    const auto travel =
        speed * kFlingTimeConstant * -std::expm1(-kFlingDuration.count() / kFlingTimeConstant);
    const auto target = std::clamp(offset + travel, 0.0, limit);
    if (target == offset) {
        return false;
    }
    origin_        = offset;
    target_        = target;
    initial_slope_ = speed * kFlingDuration.count();
    duration_      = kFlingDuration;
    start_         = now;
    wheel_segment_ = false;
    return true;
}

/**
 * @brief Apply accumulated system momentum or sample the current client-side scroll curve.
 * @param now Animation sample time.
 * @param limit Maximum current scroll offset.
 * @return Current bounded position, or no value when inactive.
 */
std::optional<double> ScrollMotion::Advance(
    std::chrono::steady_clock::time_point now,
    double                                limit) noexcept {
    if (const auto native = std::exchange(native_target_, std::nullopt)) {
        return std::clamp(*native, 0.0, limit);
    }
    if (!start_) {
        return {};
    }
    const auto progress = GetProgress(now);
    const auto position = std::clamp(SamplePosition(progress), 0.0, limit);

    /*
     * Resizing or removing content can put the destination beyond the new edge.
     */
    if (progress == 1.0 || position == std::clamp(target_, 0.0, limit)) {
        Cancel();
    }
    return position;
}

/**
 * @brief Normalize the elapsed time of an active wheel segment.
 * @param now Timestamp at which to sample the segment.
 * @return Fraction elapsed in the closed range from zero to one.
 */
double ScrollMotion::GetProgress(std::chrono::steady_clock::time_point now) const noexcept {
    const auto elapsed = std::chrono::duration<double>(now - *start_);
    return std::clamp(elapsed / duration_, 0.0, 1.0);
}

/**
 * @brief Sample accumulated wheel easing or exponential client-side inertia.
 * @param progress Normalized time of the current segment.
 * @return Unclamped position in logical pixels.
 */
double ScrollMotion::SamplePosition(double progress) const noexcept {
    if (!wheel_segment_) {
        if (progress == 1) {
            return target_;
        }
        const auto decay = -std::expm1(-duration_.count() * progress / kFlingTimeConstant);
        return origin_ + initial_slope_ * (kFlingTimeConstant / duration_.count()) * decay;
    }
    const auto remaining = 1.0 - progress;
    const auto blend     = progress * progress * (3.0 - 2.0 * progress);
    return std::lerp(origin_, target_, blend) + initial_slope_ * progress * remaining * remaining;
}

/**
 * @brief Differentiate the interpolation to keep velocity continuous across a new wheel step.
 * @param progress Normalized time of the current segment.
 * @return Signed logical pixels per segment duration.
 */
double ScrollMotion::SampleSlope(double progress) const noexcept {
    return (1.0 - progress) *
           (initial_slope_ * (1.0 - 3.0 * progress) + 6.0 * (target_ - origin_) * progress);
}

/**
 * @brief Report whether pending motion should be sampled again.
 * @return True while a damping segment is active.
 */
bool ScrollMotion::IsActive() const noexcept {
    return start_ || native_target_;
}

}
