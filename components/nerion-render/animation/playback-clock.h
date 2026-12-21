/**
 * @file playback-clock.h
 * @brief Maps the mixer timeline to one animation action's clip samples.
 */

#ifndef NXR_RENDER_ANIMATION_PLAYBACK_CLOCK_H
#define NXR_RENDER_ANIMATION_PLAYBACK_CLOCK_H

#include "loop.h"
#include "playback-warp.h"

#include <cstdint>
#include <optional>

namespace XOS::Nerion::Detail {

/**
 * @brief Boundary information from a single clock advance.
 */
struct PlaybackBoundary {
    /**
     * @brief Signed number of loop boundaries crossed, excluding terminal updates.
     */
    std::int64_t loop_delta_{};

    /**
     * @brief Whether the clip reached its terminal boundary during the update.
     */
    bool finished_{};
};

/**
 * @brief Own one action's timing, loop policy, and optional warp.
 * @details Reset on activation, then query Sample() while evaluating the action's bindings.
 */
class PlaybackClock final {
public:

    /**
     * @brief Set the loop policy without restarting the timeline.
     * @param mode How to play the clip when it reaches an endpoint.
     * @param repetitions Number of traversals, or empty for an infinite repeating mode.
     */
    void SetLoop(AnimationLoop mode, std::optional<unsigned> repetitions) noexcept;

    /**
     * @brief Set whether a completed action continues contributing its terminal sample.
     * @param clamp True to hold the last pose.
     */
    void SetClampWhenFinished(bool clamp) noexcept;

    /**
     * @brief Freeze or resume the action independently of the mixer's clock.
     * @param paused True to hold the current sample until resumed.
     * @param time Current mixer clock, in seconds.
     * @param length Duration of the clip, in seconds.
     */
    void SetPaused(bool paused, double time, double length) noexcept;

    /**
     * @brief Start playback at the beginning, retaining the configured loop and clamp policy.
     * @param time Mixer clock at activation.
     */
    void Reset(double time) noexcept;

    /**
     * @brief Schedule a rate ramp while preserving the current clip phase.
     * @param time Mixer clock at scheduling.
     * @param duration Positive fade duration.
     * @param length Positive duration of the bound clip.
     * @param from Initial rate in clip seconds per mixer second.
     * @param to Final rate in clip seconds per mixer second.
     */
    void Warp(double time, double duration, double length, double from, double to) noexcept;

    /**
     * @brief Advance the incremental warp clock when the action is playing.
     * @param time Mixer clock after the update.
     * @param delta Signed number of mixer seconds to advance.
     * @param length Clip duration in seconds.
     */
    void Advance(double time, double delta, double length) noexcept {
        // Ordinary clips sample the absolute mixer clock and need no per-action step.
        if (warp_ && !paused_) {
            warp_->Advance(time, delta, Period(length));
        }
    }

    /**
     * @brief Advance the clock and report the boundaries crossed by the current frame.
     * @param previous Previous mixer time in seconds.
     * @param time Mixer clock after the update.
     * @param delta Signed mixer step in seconds.
     * @param length Clip duration in seconds.
     * @return Loop count or a terminal boundary, with an empty result when nothing crossed.
     */
    [[nodiscard]] PlaybackBoundary
    ObserveAdvance(double previous, double time, double delta, double length) noexcept;

    /**
     * @brief Recompute the warped phase for an absolute timeline position.
     * @param time Requested mixer clock in seconds.
     * @param length Clip duration in seconds.
     */
    void Seek(double time, double length) noexcept;

    /**
     * @brief Resolve the pose to mix, accounting for repetition limits and terminal clamping.
     * @param time Current mixer clock.
     * @param length Clip duration in seconds.
     * @return Clip-local sample, or empty when a completed action releases its bindings' weight.
     */
    [[nodiscard]] std::optional<double> Sample(double time, double length) const noexcept;

    /**
     * @brief Check whether playback reached a terminal boundary in the selected mode.
     * @param time Current mixer clock.
     * @param length Clip duration in seconds.
     * @return True when another Play request should restart this action.
     */
    [[nodiscard]] bool Finished(double time, double length) const noexcept;

private:

    /**
     * @brief Resolve elapsed clip time before applying the loop policy.
     * @param time Mixer position in seconds.
     * @param length Clip length, used to reduce extreme times in an infinite loop.
     * @return Elapsed clock time including the current action's offset.
     */
    [[nodiscard]] double Elapsed(double time, double length) const noexcept;

    /**
     * @brief Find the finite playback span, or infinity for an unrestricted loop.
     * @param length Duration of one traversal.
     * @return Clip seconds at the positive playback limit.
     */
    [[nodiscard]] double Limit(double length) const noexcept;

    /**
     * @brief Get the repeating clock period, or zero when loop counts must be retained.
     * @param length Duration of one traversal.
     * @return Period in clip seconds, twice a traversal for infinite ping-pong.
     */
    [[nodiscard]] double Period(double length) const noexcept;

    /**
     * @brief Mixer anchor and clip progress at that anchor.
     */
    double start_{};
    double offset_{};

    /**
     * @brief Frozen elapsed time during an explicit pause and active rate ramp, when present.
     */
    std::optional<double>       paused_;
    std::optional<PlaybackWarp> warp_;

    /**
     * @brief Authored loop policy, traversal count and whether to retain a terminal pose.
     */
    AnimationLoop           mode_{AnimationLoop::REPEAT};
    std::optional<unsigned> repetitions_;
    bool                    clamp_{};
};

}  // namespace XOS::Nerion::Detail
#endif
