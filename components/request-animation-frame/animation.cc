/**
 * @file animation.cc
 * @brief Repeat one-shot requests while their playback session remains active.
 */

#include "animation.h"

#include <algorithm>
#include <optional>
#include <utility>

namespace XOS::Animation {

/**
 * @brief Isolate one Start call so reentrant changes cannot revive an old loop.
 */
struct Animation::Run {
    /**
     * @brief Owned callback, preserved during self-cancellation.
     */
    Tick tick_;

    /**
     * @brief Borrowed native target or null for the primary display.
     */
    void* window_;

    /**
     * @brief Single outstanding or currently executing request.
     */
    FrameHandle frame_;

    /**
     * @brief Last frame time in milliseconds. Zero is a valid first timestamp.
     */
    std::optional<double> previous_;

    /**
     * @brief Cleared by Stop before any application resources are released.
     */
    bool active_ = true;
};

/**
 * @brief Revoke outstanding work on the owning UI thread.
 */
Animation::~Animation() {
    Stop();
}

/**
 * @brief Begin a fresh timeline and replace any pending request.
 * @param tick Copied application callback, or empty to reset.
 * @param window Borrowed native target or null for the primary display.
 * @return Initial frame state including scheduling errors.
 */
FrameState Animation::Start(const Tick& tick, void* window) {
    /*
     * Copy before stopping so the old session survives a failing callback copy.
     */
    auto next = tick ? std::make_shared<Run>(tick, window) : nullptr;
    Stop();
    stopped_ = FrameState::INVALID;
    run_     = std::move(next);
    if (run_) {
        Queue(run_);
    }
    return State();
}

/**
 * @brief Detach before cancellation to tolerate callback capture destruction.
 */
void Animation::Stop() noexcept {
    if (!run_) {
        return;
    }

    /*
     * A running one-shot cannot be cancelled. Disable its continuation instead.
     */
    auto run     = std::move(run_);
    run->active_ = false;
    CancelAnimationFrame(run->frame_);
    const auto state = GetAnimationFrameStatus(run->frame_);
    stopped_         = state == FrameState::RUNNING ? FrameState::CANCELLED : state;
}

/**
 * @brief Read the underlying request while the session exists.
 * @return Current request state or the last stopped state.
 */
FrameState Animation::State() const noexcept {
    return run_ ? GetAnimationFrameStatus(run_->frame_) : stopped_;
}

/**
 * @brief Include callback execution in the active interval.
 * @return True for pending and running frames.
 */
bool Animation::IsRunning() const noexcept {
    const auto state = State();
    return state == FrameState::PENDING || state == FrameState::RUNNING;
}

/**
 * @brief Schedule the successor only after application code returns successfully.
 * @param run Active session belonging to one Start call.
 */
void Animation::Queue(const std::shared_ptr<Run>& run) {
    run->frame_ = RequestAnimationFrame(
        [weak = std::weak_ptr<Run>(run)](double now) {
            /*
             * Hold only the session across user code. The owner may disappear inside tick_.
             */
            const auto current = weak.lock();
            if (!current || !current->active_) {
                return;
            }

            /*
             * Clamp negative deltas when the native clock changes after a monitor switch.
             */
            const double delta = std::max(0.0, now - current->previous_.value_or(now));
            current->previous_ = now;
            current->tick_(now, delta);
            if (current->active_) {
                Queue(current);
            }
        },
        run->window_);
}

}
