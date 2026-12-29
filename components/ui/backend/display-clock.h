/**
 * @file display-clock.h
 * @brief Maps window-specific native refresh timestamps to the UI animation clock.
 */

#ifndef XOS_UI_BACKEND_DISPLAY_CLOCK_H
#define XOS_UI_BACKEND_DISPLAY_CLOCK_H

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <optional>
#include <utility>

namespace XOS::UI::Detail {

/**
 * @brief Preserve native frame intervals when the desktop event queue delays delivery.
 */
class DisplayClock final {
public:

    /**
     * @brief Clock shared with the rest of the window event loop.
     */
    using Clock = std::chrono::steady_clock;

    /**
     * @brief Forget the previous output's time domain when the window switches displays.
     */
    void ResetSource() noexcept {
        previous_native_.reset();
    }

    /**
     * @brief Sample one delivered refresh, using native deltas within one clock domain.
     * @param native Display-server microseconds when the platform provides them.
     * @param received Local time of the callback or the vertical-blank worker's notification.
     * @return Nondecreasing animation time in the process monotonic clock domain.
     */
    Clock::time_point Sample(
        std::optional<std::uint64_t> native,
        Clock::time_point            received) noexcept {
        using namespace std::chrono;
        const auto last    = std::exchange(previous_native_, native);
        auto       sampled = std::max(received, time_);
        if (native && last && *native > *last) {
            /*
             * A replaced compositor can change epochs without first notifying the window.
             * Bound the delta in unsigned space before converting it to a signed duration.
             */
            const auto elapsed = *native - *last;
            const auto limit   = duration_cast<microseconds>(sampled - time_ + seconds(1)).count();
            if (elapsed <= static_cast<std::uint64_t>(limit)) {
                const auto candidate = time_ + microseconds(static_cast<std::int64_t>(elapsed));

                /*
                 * Never carry a queue stall into the following animation. Ordinary
                 * jitter keeps the hardware interval, long stalls rebase on delivery.
                 */
                if (candidate >= received - milliseconds(50)) {
                    /*
                     * A faster delivery after a delayed tick can put the extrapolated
                     * timestamp in the future. A deadline for this tick must be due now.
                     */
                    sampled = std::min(candidate, sampled);
                }
            }
        }
        return time_ = sampled;
    }

private:

    /**
     * @brief Last delivered sample, carried across monitor changes to preserve continuity.
     */
    Clock::time_point time_{};

    /**
     * @brief Last timestamp from the currently selected native display source.
     */
    std::optional<std::uint64_t> previous_native_;
};

}

#endif
