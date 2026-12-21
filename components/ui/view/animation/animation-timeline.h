/**
 * @file animation-timeline.h
 * @brief Samples playback independently of property callbacks and native windows.
 */

#ifndef NXR_UI_VIEW_ANIMATION_TIMELINE_H
#define NXR_UI_VIEW_ANIMATION_TIMELINE_H

#include "animation-options.h"

#include <optional>

namespace XOS::UI::Detail {

/**
 * @brief One property update on a drawable frame.
 */
struct AnimationSample {
    /**
     * @brief Interpolated progress in the current direction, including easing overshoot.
     */
    double progress_;

    /**
     * @brief True when this sample also settles the animation.
     */
    bool final_;
};

/**
 * @brief Tracks monotonic playback, including suspended time and repeat direction.
 */
class AnimationTimeline final {
public:

    /**
     * @brief Store validated options relative to the animation's scheduling time.
     * @param options Playback configuration satisfying IsValid.
     * @param now Time the track was scheduled on the UI thread.
     */
    AnimationTimeline(
        const AnimationOptions&               options,
        std::chrono::steady_clock::time_point now) noexcept;

    /**
     * @brief Validate durations before converting to the clock's finer units.
     * @param options Proposed playback configuration.
     * @return True when the duration and delay are supported.
     */
    [[nodiscard]] static bool IsValid(const AnimationOptions& options) noexcept;

    /**
     * @brief Read the earliest time at which the track can contribute a visible sample.
     * @return Monotonic start, including configured delay and resumed time.
     */
    [[nodiscard]] std::chrono::steady_clock::time_point GetStart() const noexcept;

    /**
     * @brief Determine the length of all finite traversals, excluding the initial delay.
     * @return Total playback duration, or no value for an indefinite track.
     */
    [[nodiscard]] std::optional<std::chrono::milliseconds> GetDuration() const noexcept;

    /**
     * @brief Query whether the track currently holds its displayed value.
     * @return True while suspended.
     */
    [[nodiscard]] bool IsPaused() const noexcept;

    /**
     * @brief Record when the playback clock was suspended.
     * @param now Current monotonic time.
     * @return True when a playing track became paused.
     */
    bool Pause(std::chrono::steady_clock::time_point now) noexcept;

    /**
     * @brief Exclude the paused time before allowing the next sample.
     * @param now Current monotonic time.
     * @return True when a paused track resumed.
     */
    bool Resume(std::chrono::steady_clock::time_point now) noexcept;

    /**
     * @brief Rebase the clock at a requested position and evaluate that position.
     * @param position Time from the playback origin, excluding the configured delay.
     * @param now Monotonic timestamp for the adjustment.
     * @return Eased progress, or no value when the offset exceeds the clock range.
     */
    [[nodiscard]] std::optional<double> Seek(
        std::chrono::duration<double, std::milli> position,
        std::chrono::steady_clock::time_point     now) noexcept;

    /**
     * @brief Restore the original delay and start playback, even when paused.
     * @param now Monotonic timestamp for the restart.
     * @return Eased progress at the original start pose.
     */
    [[nodiscard]] double Restart(std::chrono::steady_clock::time_point now) noexcept;

    /**
     * @brief Evaluate the timeline at the current frame.
     * @param now Monotonic frame timestamp.
     * @param paced True when the window can continue on its native display clock.
     * @return A sample, or no value before the delay ends or while paused.
     */
    [[nodiscard]] std::optional<AnimationSample> Sample(
        std::chrono::steady_clock::time_point now,
        bool                                  paced) const noexcept;

    /**
     * @brief Resolve the endpoint when a caller explicitly finishes this track.
     * @param now Monotonic finishing time.
     * @return Endpoint of the last finite traversal or the current indefinite traversal.
     */
    [[nodiscard]] double Finish(std::chrono::steady_clock::time_point now) const noexcept;

private:

    /**
     * @brief Evaluate an elapsed time at or after the playback origin.
     * @param elapsed Nonnegative traversal time.
     * @return Eased directional progress and completion status.
     */
    [[nodiscard]] AnimationSample Evaluate(
        std::chrono::steady_clock::duration elapsed) const noexcept;

    /**
     * @brief Tell whether the given traversal winds back toward the origin.
     * @param iteration Zero-based traversal index.
     * @return True for a reverse traversal.
     */
    [[nodiscard]] bool IsReverse(std::uint64_t iteration) const noexcept;

    /**
     * @brief Stored playback settings for this animation.
     */
    AnimationOptions options_;

    /**
     * @brief First playback time after the configured delay.
     */
    std::chrono::steady_clock::time_point start_;

    /**
     * @brief Time at which playback was paused, or no value while it is eligible to run.
     */
    std::optional<std::chrono::steady_clock::time_point> paused_;
};

}

#endif
