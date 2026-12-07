/**
 * @file key.h
 * @brief Defines layout-independent key identities for portable shortcuts.
 */

#ifndef NXR_HOOKER_KEY_H
#define NXR_HOOKER_KEY_H

#include <cstdint>

namespace XOS::Hooker {

/**
 * @brief Identifies common physical keys by their position on a US ANSI keyboard.
 * @details Letters and digits describe key positions. Use the native code for keys outside
 *          this set or when the installed backend cannot identify a position.
 */
enum class Key : std::uint8_t {
    /**
     * @brief The native input has no known portable position.
     */
    UNKNOWN,
    /**
     * @brief Letter A position.
     */
    A,
    /**
     * @brief Letter B position.
     */
    B,
    /**
     * @brief Letter C position.
     */
    C,
    /**
     * @brief Letter D position.
     */
    D,
    /**
     * @brief Letter E position.
     */
    E,
    /**
     * @brief Letter F position.
     */
    F,
    /**
     * @brief Letter G position.
     */
    G,
    /**
     * @brief Letter H position.
     */
    H,
    /**
     * @brief Letter I position.
     */
    I,
    /**
     * @brief Letter J position.
     */
    J,
    /**
     * @brief Letter K position.
     */
    K,
    /**
     * @brief Letter L position.
     */
    L,
    /**
     * @brief Letter M position.
     */
    M,
    /**
     * @brief Letter N position.
     */
    N,
    /**
     * @brief Letter O position.
     */
    O,
    /**
     * @brief Letter P position.
     */
    P,
    /**
     * @brief Letter Q position.
     */
    Q,
    /**
     * @brief Letter R position.
     */
    R,
    /**
     * @brief Letter S position.
     */
    S,
    /**
     * @brief Letter T position.
     */
    T,
    /**
     * @brief Letter U position.
     */
    U,
    /**
     * @brief Letter V position.
     */
    V,
    /**
     * @brief Letter W position.
     */
    W,
    /**
     * @brief Letter X position.
     */
    X,
    /**
     * @brief Letter Y position.
     */
    Y,
    /**
     * @brief Letter Z position.
     */
    Z,
    /**
     * @brief Top-row digit 0.
     */
    DIGIT_0,
    /**
     * @brief Top-row digit 1.
     */
    DIGIT_1,
    /**
     * @brief Top-row digit 2.
     */
    DIGIT_2,
    /**
     * @brief Top-row digit 3.
     */
    DIGIT_3,
    /**
     * @brief Top-row digit 4.
     */
    DIGIT_4,
    /**
     * @brief Top-row digit 5.
     */
    DIGIT_5,
    /**
     * @brief Top-row digit 6.
     */
    DIGIT_6,
    /**
     * @brief Top-row digit 7.
     */
    DIGIT_7,
    /**
     * @brief Top-row digit 8.
     */
    DIGIT_8,
    /**
     * @brief Top-row digit 9.
     */
    DIGIT_9,
    /**
     * @brief Escape.
     */
    ESCAPE,
    /**
     * @brief Tab.
     */
    TAB,
    /**
     * @brief Main keyboard enter.
     */
    ENTER,
    /**
     * @brief Numeric keypad enter.
     */
    KEYPAD_ENTER,
    /**
     * @brief Space bar.
     */
    SPACE,
    /**
     * @brief Backspace.
     */
    BACKSPACE,
    /**
     * @brief Forward delete.
     */
    FORWARD_DELETE,
    /**
     * @brief Home.
     */
    HOME,
    /**
     * @brief End.
     */
    END,
    /**
     * @brief Page up.
     */
    PAGE_UP,
    /**
     * @brief Page down.
     */
    PAGE_DOWN,
    /**
     * @brief Up arrow.
     */
    ARROW_UP,
    /**
     * @brief Down arrow.
     */
    ARROW_DOWN,
    /**
     * @brief Left arrow.
     */
    ARROW_LEFT,
    /**
     * @brief Right arrow.
     */
    ARROW_RIGHT,
    /**
     * @brief Left Shift.
     */
    LEFT_SHIFT,
    /**
     * @brief Right Shift.
     */
    RIGHT_SHIFT,
    /**
     * @brief Left Control.
     */
    LEFT_CONTROL,
    /**
     * @brief Right Control.
     */
    RIGHT_CONTROL,
    /**
     * @brief Left Alt or Option.
     */
    LEFT_ALT,
    /**
     * @brief Right Alt or Option.
     */
    RIGHT_ALT,
    /**
     * @brief Left Windows, Super, or Command.
     */
    LEFT_META,
    /**
     * @brief Right Windows, Super, or Command.
     */
    RIGHT_META,
    /**
     * @brief Caps Lock.
     */
    CAPS_LOCK,
    /**
     * @brief F1.
     */
    F1,
    /**
     * @brief F2.
     */
    F2,
    /**
     * @brief F3.
     */
    F3,
    /**
     * @brief F4.
     */
    F4,
    /**
     * @brief F5.
     */
    F5,
    /**
     * @brief F6.
     */
    F6,
    /**
     * @brief F7.
     */
    F7,
    /**
     * @brief F8.
     */
    F8,
    /**
     * @brief F9.
     */
    F9,
    /**
     * @brief F10.
     */
    F10,
    /**
     * @brief F11.
     */
    F11,
    /**
     * @brief F12.
     */
    F12,
};

}  // namespace XOS::Hooker

#endif  // NXR_HOOKER_KEY_H
