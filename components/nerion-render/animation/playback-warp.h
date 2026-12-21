/**
 * @file playback-warp.h
 * @brief Relative clip playback speed during a phase-matched animation crossfade.
 */

#ifndef NXR_RENDER_ANIMATION_PLAYBACK_WARP_H
#define NXR_RENDER_ANIMATION_PLAYBACK_WARP_H

namespace XOS::Nerion::Detail {

/**
 * @brief Retain the phase and speed interval of one warped playback action.
 * @details Schedule with positive transition and clip lengths. Advance() follows frame deltas,
 * while Seek() samples the continuous ramp from the recorded phase at its start.
 */
struct PlaybackWarp {
    /**
     * @brief Mixer time at scheduling and transition length in seconds.
     */
    double start_{};
    double duration_{};

    /**
     * @brief Clip seconds played per mixer second at the two ramp endpoints.
     */
    double from_{1};
    double to_{1};

    /**
     * @brief Anchor for absolute seeking and clip time at and after that anchor.
     */
    double seek_time_{};
    double start_phase_{};
    double phase_{};

    /**
     * @brief Advance by a signed frame step using the speed at its ending clock time.
     * @param time Mixer clock at the end of the current frame.
     * @param delta Unscaled frame length in seconds, signed for reverse playback.
     * @param period Infinite loop period in clip seconds, or zero to retain elapsed time.
     */
    void Advance(double time, double delta, double period) noexcept;

    /**
     * @brief Sample the current ramp at an absolute mixer time without replaying its frames.
     * @param time Requested mixer position, possibly outside the interval.
     * @param period Infinite loop period in clip seconds, or zero to retain elapsed time.
     */
    void Seek(double time, double period) noexcept;

    /**
     * @brief Keep the mixer-time speed ramp while resuming from a frozen phase.
     * @param time Mixer clock at which motion resumes.
     * @param phase Clip time held during the pause.
     */
    void Rebase(double time, double phase) noexcept;
};

}  // namespace XOS::Nerion::Detail
#endif
