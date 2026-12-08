/**
 * @file global-input-event.h
 * @brief Describes input observed in the operating system's desktop session.
 */

#ifndef NXR_PLATFORM_BACKEND_DESKTOP_GLOBAL_INPUT_EVENT_H
#define NXR_PLATFORM_BACKEND_DESKTOP_GLOBAL_INPUT_EVENT_H

#include "../status/pointer-position.h"

#include <cstdint>
#include <functional>
#include <optional>

namespace XOS::Platform {

/**
 * @brief Selects the devices to observe.
 */
enum class GlobalInputDevice {
    /**
     * @brief Keyboard only.
     */
    KEYBOARD,
    /**
     * @brief Mouse movement, buttons and scroll.
     */
    MOUSE,
    /**
     * @brief Both keyboard and mouse.
     */
    KEYBOARD_AND_MOUSE
};

/**
 * @brief Identifies one native input notification.
 */
enum class GlobalInputEventKind {
    /**
     * @brief A key went down or the system repeated a held key.
     */
    KEY_PRESSED,
    /**
     * @brief A key went up.
     */
    KEY_RELEASED,
    /**
     * @brief A platform reported a change in modifier state instead of a key transition.
     */
    MODIFIERS_CHANGED,
    /**
     * @brief The pointer moved, including during a drag.
     */
    POINTER_MOVED,
    /**
     * @brief A pointer button went down.
     */
    MOUSE_BUTTON_PRESSED,
    /**
     * @brief A pointer button went up.
     */
    MOUSE_BUTTON_RELEASED,
    /**
     * @brief The device reported wheel or scroll input.
     */
    SCROLLED,
    /**
     * @brief The native listener stopped delivering events. Subscribe again to recover.
     */
    SOURCE_LOST,
    /**
     * @brief One or more input events were dropped before delivery to the callback.
     * @details Discard tracked key, modifier and button state. Later events can be processed
     * by the same subscription. Only the event kind is populated.
     */
    EVENTS_DROPPED
};

/**
 * @brief Identifies common pointer buttons across desktops.
 */
enum class GlobalMouseButton {
    /**
     * @brief The event does not describe a mouse button.
     */
    NONE,
    /**
     * @brief Left button.
     */
    LEFT,
    /**
     * @brief Right button.
     */
    RIGHT,
    /**
     * @brief Middle button, typically wheel press.
     */
    MIDDLE,
    /**
     * @brief First auxiliary button.
     */
    BACK,
    /**
     * @brief Second auxiliary button.
     */
    FORWARD,
    /**
     * @brief A button outside the standard set.
     */
    OTHER
};

/**
 * @brief Carries the fields available for one input event without translating keys to text.
 */
struct GlobalInputEvent {
    /**
     * @brief Event category.
     */
    GlobalInputEventKind kind_;
    /**
     * @brief Platform key or button code when applicable. Codes differ across operating systems.
     */
    std::uint32_t native_code_ = 0;
    /**
     * @brief Native modifier flags for a modifier state notification.
     */
    std::uint64_t native_modifiers_ = 0;
    /**
     * @brief Common button identity for a button transition.
     */
    GlobalMouseButton button_ = GlobalMouseButton::NONE;
    /**
     * @brief Event coordinates when supplied by the native input provider.
     */
    std::optional<PointerPosition> position_;
    /**
     * @brief Horizontal scroll units, positive toward the right.
     */
    double scroll_x_ = 0;
    /**
     * @brief Vertical scroll units, positive upward.
     */
    double scroll_y_ = 0;
};

/**
 * @brief Receives an input event borrowed for the duration of the callback.
 */
using GlobalInputCallback = std::function<void(const GlobalInputEvent&)>;

}  // namespace XOS::Platform

#endif  // NXR_PLATFORM_BACKEND_DESKTOP_GLOBAL_INPUT_EVENT_H
