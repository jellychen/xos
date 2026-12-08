/**
 * @file display-tick.h
 * @brief Records native display callback timing for an observed frame.
 */

#ifndef NXR_UI_PLATFORM_DISPLAY_TICK_H
#define NXR_UI_PLATFORM_DISPLAY_TICK_H

#include <chrono>
#include <cstdint>
#include <optional>

namespace XOS::UI {

/**
 * @brief Subscription and receipt times of a display tick consumed by a submitted frame.
 */
struct DisplayTick {
    /**
     * @brief Local monotonic time when the backend was asked to arm the tick.
     */
    std::chrono::steady_clock::time_point requested_;

    /**
     * @brief Local monotonic time when the native callback reached the UI thread.
     */
    std::chrono::steady_clock::time_point received_;

    /**
     * @brief Native display refresh counter when supplied by the backend.
     */
    std::optional<std::uint64_t> sequence_;

    /**
     * @brief Native event timestamp in microseconds in the display server's clock domain.
     */
    std::optional<std::uint64_t> native_time_us_;

    /**
     * @brief Local monotonic time when a backend worker queued the callback for UI delivery.
     */
    std::optional<std::chrono::steady_clock::time_point> posted_;
};

}

#endif
