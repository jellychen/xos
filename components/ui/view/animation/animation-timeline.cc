/**
 * @file animation-timeline.cc
 * @brief Evaluates delayed, repeating and reversible playback without integrating frame deltas.
 */

#include "animation-timeline.h"

#include <algorithm>
#include <cmath>

namespace XOS::UI::Detail {

/**
 * @brief Retain playback parameters and the delayed start boundary.
 * @param options Validated playback configuration.
 * @param now Monotonic scheduling time.
 */
AnimationTimeline::AnimationTimeline(
    const AnimationOptions&               options,
    std::chrono::steady_clock::time_point now) noexcept
    : options_(options), start_(now + options.delay_) {
    if (!options.autoplay_) {
        paused_ = now;
    }
}

/**
 * @brief Bound individual time intervals before converting them to steady clock durations.
 * @param options Proposed timing configuration.
 * @return True for a positive duration and nonnegative delay within the supported limit.
 */
bool AnimationTimeline::IsValid(const AnimationOptions& options) noexcept {
    constexpr auto kLimit = std::chrono::hours(24);
    return options.duration_.count() > 0 && options.duration_ <= kLimit &&
           options.delay_.count() >= 0 && options.delay_ <= kLimit;
}

/**
 * @brief Expose the first eligible sample boundary to the frame scheduler.
 * @return Scheduled monotonic time.
 */
std::chrono::steady_clock::time_point AnimationTimeline::GetStart() const noexcept {
    return start_;
}

/**
 * @brief Compute the configured playback length without converting to clock ticks.
 * @return Total finite duration or no value for an indefinite track.
 */
std::optional<std::chrono::milliseconds> AnimationTimeline::GetDuration() const noexcept {
    if (options_.iterations_ == 0) {
        return {};
    }
    return options_.duration_ * options_.iterations_;
}

/**
 * @brief Query the paused marker used to freeze progress and remaining delay.
 * @return True while suspended.
 */
bool AnimationTimeline::IsPaused() const noexcept {
    return paused_.has_value();
}

/**
 * @brief Freeze the timeline without sampling or changing its current property value.
 * @param now Monotonic suspension timestamp.
 * @return True if this call changed playback state.
 */
bool AnimationTimeline::Pause(std::chrono::steady_clock::time_point now) noexcept {
    if (paused_) {
        return false;
    }
    paused_ = now;
    return true;
}

/**
 * @brief Move the start by the time spent paused, preserving progress or remaining delay.
 * @param now Monotonic resume timestamp.
 * @return True if this call resumed the animation.
 */
bool AnimationTimeline::Resume(std::chrono::steady_clock::time_point now) noexcept {
    if (!paused_) {
        return false;
    }
    start_ += now - *paused_;
    paused_.reset();
    return true;
}

/**
 * @brief Move the clock origin so the requested pose is current.
 * @param position Logical time excluding the outer delay.
 * @param now Timestamp for a running track.
 * @return Eased progress when the seek was representable.
 */
std::optional<double> AnimationTimeline::Seek(
    std::chrono::duration<double, std::milli> position,
    std::chrono::steady_clock::time_point     now) noexcept {
    using Clock = std::chrono::steady_clock;
    if (!std::isfinite(position.count())) {
        return {};
    }
    position = std::max(position, decltype(position)::zero());
    if (const auto duration = GetDuration()) {
        position = std::min(position, decltype(position)(*duration));
    }

    /*
     * Leave room for monotonic timestamps and future pause/resume adjustments.
     */
    if (!(position <= Clock::duration::max() / 2)) {
        return {};
    }
    const auto elapsed = std::chrono::duration_cast<Clock::duration>(position);
    start_             = paused_.value_or(now) - elapsed;
    return Evaluate(elapsed).progress_;
}

/**
 * @brief Start the original sequence again, preserving its configured initial delay.
 * @param now Current monotonic time.
 * @return Eased progress of the first traversal's starting pose.
 */
double AnimationTimeline::Restart(std::chrono::steady_clock::time_point now) noexcept {
    start_ = now + options_.delay_;
    paused_.reset();
    return Evaluate({}).progress_;
}

/**
 * @brief Compute direction in constant time even after missed display frames.
 * @param iteration Zero-based traversal index.
 * @return True if that traversal moves toward the start value.
 */
bool AnimationTimeline::IsReverse(std::uint64_t iteration) const noexcept {
    return options_.reversed_ != (options_.alternate_ && iteration % 2 != 0);
}

/**
 * @brief Apply the current traversal's easing and determine whether it completes playback.
 * @param now Sample timestamp on the window's monotonic clock.
 * @param paced True if future native display ticks can drive playback.
 * @return Sample to apply, or no value while delayed or paused.
 */
std::optional<AnimationSample> AnimationTimeline::Sample(
    std::chrono::steady_clock::time_point now,
    bool                                  paced) const noexcept {
    if (paused_) {
        return {};
    }
    if (!paced) {
        const auto last = options_.iterations_ != 0 ? options_.iterations_ - 1 : 0;
        return AnimationSample{IsReverse(last) ? 0.0 : 1.0, true};
    }
    if (now < start_) {
        return {};
    }
    return Evaluate(now - start_);
}

/**
 * @brief Evaluate directional progress without consulting playback or scheduling state.
 * @param elapsed Nonnegative time from the first traversal's origin.
 * @return Sample at that time, including the finite endpoint.
 */
AnimationSample AnimationTimeline::Evaluate(
    std::chrono::steady_clock::duration elapsed) const noexcept {
    const auto duration = std::chrono::steady_clock::duration(options_.duration_);

    /*
     * Divide first so a long finite timeline never overflows by multiplying its duration.
     */
    const auto iteration = static_cast<std::uint64_t>(elapsed / duration);
    if (options_.iterations_ != 0 && iteration >= options_.iterations_) {
        return {IsReverse(options_.iterations_ - 1) ? 0.0 : 1.0, true};
    }
    const auto fraction = static_cast<double>((elapsed % duration).count()) / duration.count();
    return {options_.easing_.Evaluate(IsReverse(iteration) ? 1 - fraction : fraction), false};
}

/**
 * @brief Settle a finite animation at its final endpoint or end the current indefinite traversal.
 * @param now Time at which an explicit finish was requested.
 * @return Zero for an ending reverse traversal, otherwise one.
 */
double AnimationTimeline::Finish(std::chrono::steady_clock::time_point now) const noexcept {
    const auto elapsed =
        std::max(paused_.value_or(now) - start_, std::chrono::steady_clock::duration{});
    const auto iteration =
        options_.iterations_ != 0
            ? options_.iterations_ - 1
            : static_cast<std::uint64_t>(
                  elapsed / std::chrono::steady_clock::duration(options_.duration_));
    return IsReverse(iteration) ? 0.0 : 1.0;
}

}
