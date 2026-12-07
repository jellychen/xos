/**
 * @file options.h
 * @brief Selects input sources and bounds event buffering.
 */

#ifndef NXR_HOOKER_OPTIONS_H
#define NXR_HOOKER_OPTIONS_H

#include <cstddef>

namespace XOS::Hooker {

/**
 * @brief Selects which devices the hook observes.
 */
enum class Devices {
    /**
     * @brief Key presses and releases.
     */
    KEYBOARD,
    /**
     * @brief Pointer movement, buttons, and scrolling.
     */
    MOUSE,
    /**
     * @brief Both sources in a single stream.
     */
    KEYBOARD_AND_MOUSE,
};

/**
 * @brief Configures a session before the native hook is installed.
 */
struct Options {
    /**
     * @brief Input sources to observe.
     */
    Devices devices_ = Devices::KEYBOARD_AND_MOUSE;
    /**
     * @brief Buffered events, from 1 through 65,536.
     */
    std::size_t queue_capacity_ = 1024;

    /**
     * @brief Replace adjacent, unread mouse moves with the latest position.
     * @details Button, keyboard, and scroll events remain separate and ordered.
     */
    bool coalesce_motion_ = false;
};

}  // namespace XOS::Hooker

#endif  // NXR_HOOKER_OPTIONS_H
