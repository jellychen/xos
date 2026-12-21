/**
 * @file frame-clock.h
 * @brief Keep animation sampling consistent across display ticks and native repaints.
 */

#ifndef XOS_UI_VIEW_ANIMATION_FRAME_CLOCK_H
#define XOS_UI_VIEW_ANIMATION_FRAME_CLOCK_H

#include <algorithm>
#include <chrono>
#include <optional>

namespace XOS::UI::Detail {

/**
 * @brief One timeline for the main tree and popups owned by a window.
 */
class FrameClock final {
public:

    using Clock = std::chrono::steady_clock;

    /**
     * @brief Hold the sampled pose when an expose arrives between paced frames.
     * @param tick Native presentation time when this paint consumed a display tick.
     * @param now Local paint time on the same monotonic clock.
     * @param paced Whether the native display link is still available.
     * @return A nondecreasing sample. Fall back to local time when display ticks stop.
     */
    Clock::time_point
    Sample(std::optional<Clock::time_point> tick, Clock::time_point now, bool paced) noexcept {
        // Replayed timestamps cannot keep the fallback timer alive indefinitely.
        if (tick && (!last_tick_ || *tick > sample_)) {
            last_tick_ = now;
            sample_    = std::max(sample_, *tick);
        } else if (!paced || !last_tick_ || now - *last_tick_ >= std::chrono::milliseconds(50)) {
            last_tick_.reset();
            sample_ = std::max(sample_, now);
        }
        return sample_;
    }

private:

    /**
     * @brief Previous animation time and local arrival of the last display tick.
     */
    Clock::time_point                sample_{};
    std::optional<Clock::time_point> last_tick_;
};

}  // namespace XOS::UI::Detail

#endif  // XOS_UI_VIEW_ANIMATION_FRAME_CLOCK_H
