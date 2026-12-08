/**
 * @file key-event.h
 * @brief Carries native Linux key identity through the hosted scene.
 */

#ifndef NXR_UI_PLATFORM_KEY_EVENT_H
#define NXR_UI_PLATFORM_KEY_EVENT_H

#include <cstdint>

namespace XOS::UI {

/**
 * @brief Describes a key before the platform translates it into an editing command.
 */
struct KeyEvent {
    /**
     * @brief Physical key number in the XKB keymap.
     */
    std::uint32_t code_ = 0;

    /**
     * @brief XKB symbol after applying the current layout and modifiers.
     */
    std::uint32_t symbol_ = 0;

    /**
     * @brief Native event time in wrapping milliseconds, or zero when not available.
     */
    std::uint32_t time_ms_ = 0;

    /**
     * @brief True for a press or repeat and false for a release.
     */
    bool pressed_ = false;

    /**
     * @brief Whether Shift is active.
     */
    bool shift_ = false;

    /**
     * @brief Whether Control is active.
     */
    bool control_ = false;

    /**
     * @brief Whether Alt is active.
     */
    bool alt_ = false;

    /**
     * @brief Whether the desktop Super key is active.
     */
    bool super_ = false;

    /**
     * @brief Whether Caps Lock is active.
     */
    bool caps_lock_ = false;
};

}

#endif
