/**
 * @file playback-clock.cc
 * @brief Evaluate loop boundaries and pause state on one shared animation clock.
 */

#include "playback-clock.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace XOS::Nerion::Detail {
namespace {

/**
 * @brief Check for completion without wrapping a terminal sample to the next cycle.
 * @param elapsed Clip progress before folding the loop.
 * @param length Length of one clip traversal.
 * @param limit Finite positive timeline limit, or infinity for an unlimited loop.
 * @param once Whether negative elapsed time lies before a single traversal.
 * @return True when the finite interval has been exhausted.
 */
bool IsComplete(double elapsed, double length, double limit, bool once) noexcept {
    if (!std::isfinite(limit)) {
        return false;
    }
    // A zero-length finite clip still samples its static pose at the initial tick.
    if (length == 0) {
        return elapsed != 0;
    }
    return elapsed >= limit || (once ? elapsed < 0 : elapsed <= -limit);
}

/**
 * @brief Count crossed clip boundaries in constant time even for a very large frame step.
 * @param before Previous unfolded clip time.
 * @param after New unfolded clip time.
 * @param length Positive duration of one clip traversal.
 * @param direction Sign of the mixer step.
 * @return Signed boundary count with saturation for values outside int64_t.
 */
std::int64_t CountLoops(double before, double after, double length, int direction) noexcept {
    const auto magnitude = direction * (std::floor(after / length) - std::floor(before / length));
    constexpr auto kMaximum = std::numeric_limits<std::int64_t>::max();
    // A wrapped overflow fallback can reverse the apparent direction of a very large step.
    if (!(magnitude >= 0) || magnitude >= static_cast<double>(kMaximum)) {
        return direction > 0 ? kMaximum : std::numeric_limits<std::int64_t>::min();
    }
    return static_cast<std::int64_t>(magnitude) * direction;
}

}  // namespace

/**
 * @brief Change the clock's loop policy while keeping its current phase.
 * @param mode Requested playback mode.
 * @param repetitions Number of clip traversals, or empty for an infinite loop.
 */
void PlaybackClock::SetLoop(AnimationLoop mode, std::optional<unsigned> repetitions) noexcept {
    mode_ = mode;
    // A request for zero repetitions still plays a single traversal.
    repetitions_ = repetitions ? std::optional{std::max(1u, *repetitions)} : std::nullopt;
}

/**
 * @brief Set the contribution of a completed finite action.
 * @param clamp True to retain the terminal pose.
 */
void PlaybackClock::SetClampWhenFinished(bool clamp) noexcept {
    clamp_ = clamp;
}

/**
 * @brief Pause the phase or move its time origin to the resume point.
 * @param paused Whether the action's motion is paused.
 * @param time Current mixer clock in seconds.
 * @param length Clip duration in seconds.
 */
void PlaybackClock::SetPaused(bool paused, double time, double length) noexcept {
    if (paused == paused_.has_value()) {
        return;
    }
    if (paused) {
        const auto elapsed = Elapsed(time, length);
        const auto limit   = Limit(length);
        // Avoid accumulating overshoot while holding an already completed pose.
        paused_ = std::clamp(elapsed, -limit, limit);
        return;
    }
    offset_ = *paused_;
    start_  = time;
    paused_.reset();
    if (warp_) {
        // The fade still runs on mixer time. Only the progress of the clip was frozen.
        warp_->Rebase(time, offset_);
    }
}

/**
 * @brief Restart the clip at the current mixer clock and clear the previous warp.
 * @param time Mixer clock at activation.
 */
void PlaybackClock::Reset(double time) noexcept {
    start_  = time;
    offset_ = 0;
    warp_.reset();
    if (paused_) {
        // An explicitly paused action can be configured before it is activated.
        paused_ = 0;
    }
}

/**
 * @brief Anchor a speed ramp at the phase already reached by the action.
 * @param time Current mixer clock.
 * @param duration Positive length of the fade interval.
 * @param length Positive duration of the clip.
 * @param from Rate at the start of the ramp.
 * @param to Rate at the end of the ramp.
 */
void PlaybackClock::Warp(
    double time,
    double duration,
    double length,
    double from,
    double to) noexcept {
    const auto phase = Elapsed(time, length);
    warp_            = PlaybackWarp{time, duration, from, to, time, phase, phase};
}

/**
 * @brief Report an action's progression across loop or completion boundaries.
 * @param previous Mixer clock at the start of the frame.
 * @param time Mixer clock at the end of the frame.
 * @param delta Signed mixer step in seconds.
 * @param length Clip duration in seconds.
 * @return At most one event. Completion takes priority over loop boundaries in the same step.
 */
PlaybackBoundary PlaybackClock::ObserveAdvance(
    double previous, double time, double delta, double length) noexcept {
    const auto before = Elapsed(previous, length);
    Advance(time, delta, length);
    const auto after = Elapsed(time, length);
    const auto limit = Limit(length);
    const bool once = mode_ == AnimationLoop::ONCE;
    // Paused, stationary and already completed actions must not repeat a notification.
    if (before == after || IsComplete(before, length, limit, once)) {
        return {};
    }
    if (IsComplete(after, length, limit, once)) {
        return {.finished_ = true};
    }
    if (once || length == 0) {
        return {};
    }
    return {.loop_delta_ = CountLoops(before, after, length, delta < 0 ? -1 : 1)};
}

/**
 * @brief Seek a warped action without replaying the frames that led to this clock position.
 * @param time Requested mixer clock.
 * @param length Clip duration in seconds.
 */
void PlaybackClock::Seek(double time, double length) noexcept {
    if (warp_ && !paused_) {
        warp_->Seek(time, Period(length));
    }
}

/**
 * @brief Select the right sample at a loop turn or stop, before the mixer applies its weight.
 * @param time Current mixer clock.
 * @param length Clip duration in seconds.
 * @return Clip-local phase or no contribution when the finite action has finished.
 */
std::optional<double> PlaybackClock::Sample(double time, double length) const noexcept {
    const auto elapsed = Elapsed(time, length);
    const bool once    = mode_ == AnimationLoop::ONCE;
    const bool reverse = mode_ == AnimationLoop::PING_PONG;
    if (IsComplete(elapsed, length, Limit(length), once)) {
        if (!clamp_) {
            return std::nullopt;
        }
        // Every two ping-pong traversals end back at the first key, even after a large step.
        const bool atEnd = reverse ? (*repetitions_ % 2 != 0) : elapsed >= 0;
        return atEnd ? length : 0;
    }
    // The ordinary first cycle and static clips can sample without a remainder operation.
    if (length == 0 || (elapsed >= 0 && elapsed < length)) {
        return length == 0 ? 0 : elapsed;
    }
    if (reverse) {
        // Fold a signed phase through a doubled period to preserve both turning points.
        const auto phase = std::abs(std::fmod(elapsed, 2 * length));
        return phase <= length ? phase : 2 * length - phase;
    }
    const auto phase = std::fmod(elapsed, length);
    return phase < 0 ? phase + length : phase;
}

/**
 * @brief Check the authored playback interval against the action's current phase.
 * @param time Current mixer clock.
 * @param length Clip duration in seconds.
 * @return True if a finite action exhausted its interval.
 */
bool PlaybackClock::Finished(double time, double length) const noexcept {
    const auto limit = Limit(length);
    return std::isfinite(limit) &&
           IsComplete(Elapsed(time, length), length, limit, mode_ == AnimationLoop::ONCE);
}

/**
 * @brief Choose the frozen, warped or ordinary clock without losing a finite loop counter.
 * @param time Current mixer clock.
 * @param length Clip duration in seconds.
 * @return Clip progress before applying a loop, finite whenever its exact phase is needed.
 */
double PlaybackClock::Elapsed(double time, double length) const noexcept {
    if (paused_) {
        return *paused_;
    }
    if (warp_) {
        return warp_->phase_;
    }
    const auto elapsed = (time - start_) + offset_;
    if (std::isfinite(elapsed) || length == 0) {
        return elapsed;
    }
    const auto period = Period(length);
    if (period > 0) {
        // Reduce the terms separately when otherwise finite clock anchors overflow subtraction.
        return std::fmod(time, period) - std::fmod(start_, period) + std::fmod(offset_, period);
    }
    // Finite animations need only the boundary and direction once this far past the limit.
    return std::copysign(std::numeric_limits<double>::max(), elapsed);
}

/**
 * @brief Get the terminal clock position for a forward playback interval.
 * @param length Clip duration in seconds.
 * @return Maximum elapsed clip time, infinite when no traversal count was supplied.
 */
double PlaybackClock::Limit(double length) const noexcept {
    if (mode_ == AnimationLoop::ONCE) {
        return length;
    }
    return repetitions_ ? length * *repetitions_ : std::numeric_limits<double>::infinity();
}

/**
 * @brief Select a period only when large warp steps may discard whole cycles.
 * @param length Clip duration in seconds.
 * @return Loop period or zero when finite playback needs elapsed time.
 */
double PlaybackClock::Period(double length) const noexcept {
    if (mode_ == AnimationLoop::ONCE || repetitions_) {
        return 0;
    }
    return mode_ == AnimationLoop::PING_PONG ? 2 * length : length;
}

}  // namespace XOS::Nerion::Detail
