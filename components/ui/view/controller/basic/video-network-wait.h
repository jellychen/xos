/**
 * @file video-network-wait.h
 * @brief Measure cumulative network stalls separately from frame decoding.
 */

#ifndef XOS_UI_VIEW_CONTROLLER_BASIC_VIDEO_NETWORK_WAIT_H
#define XOS_UI_VIEW_CONTROLLER_BASIC_VIDEO_NETWORK_WAIT_H

#include "../../../backend/window.h"
#include <atomic>

namespace XOS::UI::Detail {

/**
 * @brief Measure cumulative network stalls separately from frame decoding.
 */
struct VideoNetworkWait {
    /**
     * @brief UI-visible while fetching.
     */
    std::atomic<Window::Clock::duration::rep> since_{};

    /**
     * @brief Worker-only current range start.
     */
    Window::Clock::time_point start_;

    /**
     * @brief Worker-only accumulated wait.
     */
    Window::Clock::duration elapsed_{};

    /**
     * @brief Keep queueing, demux and decoder work outside the buffering threshold.
     * @param active Whether this state is currently active.
     */
    void Update(bool active) noexcept {
        const auto now = Window::Clock::now();
        if (active) {
            start_ = now;
            since_.store((now.time_since_epoch() - elapsed_).count(), std::memory_order_relaxed);
        } else {
            since_.store(0, std::memory_order_relaxed);
            elapsed_ += now - start_;
        }
    }
};

}  // namespace XOS::UI::Detail

#endif  // XOS_UI_VIEW_CONTROLLER_BASIC_VIDEO_NETWORK_WAIT_H
