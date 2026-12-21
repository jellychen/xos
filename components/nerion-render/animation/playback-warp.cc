/**
 * @file playback-warp.cc
 * @brief Evaluate clip phase for stepped playback and absolute seeking.
 */

#include "playback-warp.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace XOS::Nerion::Detail {
namespace {

/**
 * @brief Scale a time delta and reduce it modulo the clip length without overflowing.
 * @param delta Signed number of seconds spent at the specified rate.
 * @param rate Clip seconds per elapsed mixer second.
 * @param period Positive infinite loop period.
 * @return Signed contribution to the wrapped phase.
 */
double WrappedStep(double delta, double rate, double period) noexcept {
    const auto scaled = delta * rate;
    if (std::isfinite(scaled)) {
        return std::fmod(scaled, period);
    }
    // Reduce in mixer time first when a large finite seek would overflow in clip time.
    return std::fmod(delta, period / std::abs(rate)) * rate;
}

/**
 * @brief Keep unwrapped progress unless the clock cannot represent the result.
 * @param phase Clip time at the start of the calculation.
 * @param elapsed Unscaled contribution from ordinary playback.
 * @param delta Length of the interval to multiply by rate.
 * @param rate Clip seconds per scaled mixer second.
 * @param period Infinite loop period, or zero for a finite action.
 * @return Finite clip progress before the loop mode is evaluated.
 */
double AddPhase(double phase, double elapsed, double delta, double rate, double period) noexcept {
    const auto result = std::fma(delta, rate, phase + elapsed);
    if (std::isfinite(result)) {
        return result;
    }
    if (period == 0) {
        return std::copysign(std::numeric_limits<double>::max(), result);
    }
    // An infinite loop only needs its phase when the elapsed clock exceeds the numeric range.
    return std::fmod(phase, period) + std::fmod(elapsed, period) + WrappedStep(delta, rate, period);
}

}  // namespace

/**
 * @brief Match an animation update that samples speed at the new mixer clock.
 * @param time Mixer clock after the update.
 * @param delta Signed update duration in seconds.
 * @param period Infinite loop period, or zero to retain elapsed time.
 */
void PlaybackWarp::Advance(double time, double delta, double period) noexcept {
    const auto elapsed = time - start_;
    // At the endpoint the last ramp speed still applies. Subsequent frames use normal speed.
    const auto rate =
        elapsed >= 0 && elapsed <= duration_ ? std::lerp(from_, to_, elapsed / duration_) : 1.0;
    phase_ = AddPhase(phase_, 0, delta, rate, period);
}

/**
 * @brief Integrate the ramp from the captured phase for a deterministic absolute seek.
 * @param time Requested mixer clock in seconds.
 * @param period Infinite loop period, or zero to retain elapsed time.
 */
void PlaybackWarp::Seek(double time, double period) noexcept {
    // Outside the ramp the clock advances at normal speed. Inside, the midpoint rate gives
    // the exact distance over the interval even when the seek crosses a turn or clip end.
    const auto begin   = std::clamp(seek_time_ - start_, 0.0, duration_);
    const auto end     = std::clamp(time - start_, 0.0, duration_);
    const auto mean    = std::lerp(from_, to_, 0.5 * (begin / duration_ + end / duration_));
    auto       elapsed = time - seek_time_;
    if (!std::isfinite(elapsed) && period > 0) {
        elapsed = std::fmod(time, period) - std::fmod(seek_time_, period);
    }
    phase_ = AddPhase(start_phase_, elapsed, end - begin, mean - 1, period);
}

/**
 * @brief Anchor the seek clock at the phase held during an explicit pause.
 * @param time Mixer clock where playback resumes.
 * @param phase Frozen elapsed clip clock.
 */
void PlaybackWarp::Rebase(double time, double phase) noexcept {
    seek_time_   = time;
    start_phase_ = phase;
    phase_       = phase;
}

}  // namespace XOS::Nerion::Detail
