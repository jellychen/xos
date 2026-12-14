/**
 * @file animation.h
 * @brief Manage a continuous animation on the caller's UI thread.
 */

#ifndef XOS_RAF_ANIMATION_H
#define XOS_RAF_ANIMATION_H

#include "request-animation-frame.h"

namespace XOS::Animation {

/**
 * @brief Own one repeating frame request. Use and destroy it on the same UI thread.
 * @details Keep the object alive for the duration of playback. Each Start replaces
 * the previous run. A callback may stop, restart or destroy its animation.
 * @code
 * XOS::Animation::Animation animation;
 * animation.Start([](double nowMs, double deltaMs) { Draw(nowMs, deltaMs); });
 * @endcode
 */
class Animation final {
public:

    /**
     * @brief Receive monotonic frame time and elapsed milliseconds since the last frame.
     * The first delta after each start is zero.
     */
    using Tick = std::function<void(double, double)>;

    /**
     * @brief Create an idle animation with INVALID state.
     */
    Animation() noexcept = default;

    /**
     * @brief Prevent two owners from controlling the same run.
     * @param other Existing owner.
     */
    Animation(const Animation& other) = delete;

    /**
     * @brief Prevent replacement by a copy of another owner.
     * @param other Existing owner.
     * @return Assignment is disabled.
     */
    Animation& operator=(const Animation& other) = delete;

    /**
     * @brief Cancel pending work before releasing the callback.
     */
    ~Animation();

    /**
     * @brief Replace the current run and request the first frame asynchronously.
     * @param tick Copied UI callback. An empty callable resets the animation to INVALID.
     * @param window Borrowed native top-level window kept alive until Stop. Null selects
     * the primary display. See RequestAnimationFrame for platform-specific handle types.
     * @return Initial request state. Only PENDING indicates a scheduled first frame.
     */
    FrameState Start(const Tick& tick, void* window = nullptr);

    /**
     * @brief Stop future frames without interrupting an executing callback. Safe to repeat.
     */
    void Stop() noexcept;

    /**
     * @brief Inspect the current run, including cancellation and scheduling errors.
     * @return INVALID before Start, otherwise the current or last frame state.
     */
    [[nodiscard]] FrameState State() const noexcept;

    /**
     * @brief Test whether the loop is waiting for a frame or executing its callback.
     * @return True while playback is active.
     */
    [[nodiscard]] bool IsRunning() const noexcept;

private:

    struct Run;

    /**
     * @brief Queue exactly one frame for a particular playback session.
     * @param run Session kept alive by its owner or the executing callback.
     */
    static void Queue(const std::shared_ptr<Run>& run);

    /**
     * @brief Current session. Queued callbacks hold weak references to avoid cycles.
     */
    std::shared_ptr<Run> run_;

    /**
     * @brief State retained after releasing the stopped session.
     */
    FrameState stopped_ = FrameState::INVALID;
};

}

#endif
