/**
 * @file event.h
 * @brief Defines the portable input event envelope and its payload fields.
 */

#ifndef NXR_HOOKER_EVENT_H
#define NXR_HOOKER_EVENT_H

#include "key.h"
#include "point.h"

#include <chrono>
#include <cstdint>
#include <optional>

namespace XOS::Hooker {

/**
 * @brief Identifies which payload fields an event carries.
 */
enum class EventType {
    /**
     * @brief A key press, which may be an auto-repeat.
     */
    KEY_DOWN,
    /**
     * @brief A key release.
     */
    KEY_UP,
    /**
     * @brief A pointer button press.
     */
    MOUSE_DOWN,
    /**
     * @brief A pointer button release.
     */
    MOUSE_UP,
    /**
     * @brief Movement, including during a drag.
     */
    MOUSE_MOVE,
    /**
     * @brief Vertical or horizontal scrolling.
     */
    MOUSE_SCROLL,
};

/**
 * @brief Provides an axis unit for scroll events.
 */
enum class ScrollUnit {
    /**
     * @brief Wheel detents on Windows and X11, fractional line deltas on macOS.
     */
    STEPS,
    /**
     * @brief Continuous macOS wheel or trackpad deltas in pixels.
     */
    PIXELS,
};

/**
 * @brief A copyable input event with the same dispatch shape on every backend.
 */
struct Event {
    /**
     * @brief Kind of input.
     */
    EventType type_ = EventType::KEY_DOWN;
    /**
     * @brief Monotonic time of capture by the library.
     */
    std::chrono::steady_clock::time_point received_at_{};
    /**
     * @brief Key events only. Win32 VK, Quartz virtual key, or X11 keycode.
     */
    std::uint32_t key_code_ = 0;
    /**
     * @brief Button events only. 1 left, 2 right, 3 middle, 4+ auxiliary.
     */
    std::uint32_t button_ = 0;
    /**
     * @brief Native pointer coordinates where provided.
     */
    std::optional<Point> position_;
    /**
     * @brief Scroll events only. Positive scrolls right.
     */
    double scroll_x_ = 0;
    /**
     * @brief Scroll events only. Positive scrolls up.
     */
    double scroll_y_ = 0;
    /**
     * @brief Unit for both scroll axes.
     */
    ScrollUnit scroll_unit_ = ScrollUnit::STEPS;
    /**
     * @brief Portable key position, or UNKNOWN when the backend has no mapping.
     */
    Key key_ = Key::UNKNOWN;

    /**
     * @brief Check for a press at the specified portable key position.
     * @param key Physical position to match.
     * @return True for a key-down event with a known position equal to key.
     */
    [[nodiscard]] bool IsKeyDown(Key key) const noexcept {
        return type_ == EventType::KEY_DOWN && key != Key::UNKNOWN && key_ == key;
    }
};

}  // namespace XOS::Hooker

#endif  // NXR_HOOKER_EVENT_H
