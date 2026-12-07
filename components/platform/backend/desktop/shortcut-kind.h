/**
 * @file shortcut-kind.h
 * @brief Names portable shortcut keys and modifier flags.
 */

#ifndef NXR_PLATFORM_BACKEND_DESKTOP_SHORTCUT_KIND_H
#define NXR_PLATFORM_BACKEND_DESKTOP_SHORTCUT_KIND_H

#include <cstdint>

namespace XOS::Platform {

/**
 * @brief Selects the key combined with modifiers in a system shortcut.
 */
enum class ShortcutKey : std::uint8_t {
    /**
     * @brief The A letter key.
     */
    A,
    /**
     * @brief The B letter key.
     */
    B,
    /**
     * @brief The C letter key.
     */
    C,
    /**
     * @brief The D letter key.
     */
    D,
    /**
     * @brief The E letter key.
     */
    E,
    /**
     * @brief The F letter key.
     */
    F,
    /**
     * @brief The G letter key.
     */
    G,
    /**
     * @brief The H letter key.
     */
    H,
    /**
     * @brief The I letter key.
     */
    I,
    /**
     * @brief The J letter key.
     */
    J,
    /**
     * @brief The K letter key.
     */
    K,
    /**
     * @brief The L letter key.
     */
    L,
    /**
     * @brief The M letter key.
     */
    M,
    /**
     * @brief The N letter key.
     */
    N,
    /**
     * @brief The O letter key.
     */
    O,
    /**
     * @brief The P letter key.
     */
    P,
    /**
     * @brief The Q letter key.
     */
    Q,
    /**
     * @brief The R letter key.
     */
    R,
    /**
     * @brief The S letter key.
     */
    S,
    /**
     * @brief The T letter key.
     */
    T,
    /**
     * @brief The U letter key.
     */
    U,
    /**
     * @brief The V letter key.
     */
    V,
    /**
     * @brief The W letter key.
     */
    W,
    /**
     * @brief The X letter key.
     */
    X,
    /**
     * @brief The Y letter key.
     */
    Y,
    /**
     * @brief The Z letter key.
     */
    Z,
    /**
     * @brief The 0 key in the number row.
     */
    DIGIT_0,
    /**
     * @brief The 1 key in the number row.
     */
    DIGIT_1,
    /**
     * @brief The 2 key in the number row.
     */
    DIGIT_2,
    /**
     * @brief The 3 key in the number row.
     */
    DIGIT_3,
    /**
     * @brief The 4 key in the number row.
     */
    DIGIT_4,
    /**
     * @brief The 5 key in the number row.
     */
    DIGIT_5,
    /**
     * @brief The 6 key in the number row.
     */
    DIGIT_6,
    /**
     * @brief The 7 key in the number row.
     */
    DIGIT_7,
    /**
     * @brief The 8 key in the number row.
     */
    DIGIT_8,
    /**
     * @brief The 9 key in the number row.
     */
    DIGIT_9,
    /**
     * @brief Function key 1.
     */
    F1,
    /**
     * @brief Function key 2.
     */
    F2,
    /**
     * @brief Function key 3.
     */
    F3,
    /**
     * @brief Function key 4.
     */
    F4,
    /**
     * @brief Function key 5.
     */
    F5,
    /**
     * @brief Function key 6.
     */
    F6,
    /**
     * @brief Function key 7.
     */
    F7,
    /**
     * @brief Function key 8.
     */
    F8,
    /**
     * @brief Function key 9.
     */
    F9,
    /**
     * @brief Function key 10.
     */
    F10,
    /**
     * @brief Function key 11.
     */
    F11,
    /**
     * @brief Function key 12.
     */
    F12,
    /**
     * @brief Space bar.
     */
    SPACE,
    /**
     * @brief Primary Return or Enter key.
     */
    ENTER,
    /**
     * @brief Tab key.
     */
    TAB,
    /**
     * @brief Escape key.
     */
    ESCAPE,
    /**
     * @brief Backward delete key.
     */
    BACKSPACE,
    /**
     * @brief Forward delete key.
     */
    DELETE_KEY,
    /**
     * @brief Left arrow.
     */
    LEFT,
    /**
     * @brief Right arrow.
     */
    RIGHT,
    /**
     * @brief Up arrow.
     */
    UP,
    /**
     * @brief Down arrow.
     */
    DOWN,
    /**
     * @brief Home key.
     */
    HOME,
    /**
     * @brief End key.
     */
    END,
    /**
     * @brief Page Up key.
     */
    PAGE_UP,
    /**
     * @brief Page Down key.
     */
    PAGE_DOWN,
};

/**
 * @brief Selects keyboard modifiers for a system shortcut.
 */
enum class ShortcutModifier : std::uint8_t {
    /**
     * @brief No modifier.
     */
    NONE = 0,
    /**
     * @brief Either Shift key.
     */
    SHIFT = 1 << 0,
    /**
     * @brief Control modifier.
     */
    CONTROL = 1 << 1,
    /**
     * @brief Alt, called Option on macOS.
     */
    ALT = 1 << 2,
    /**
     * @brief Command on macOS, Windows key on Windows, or Super on X11.
     */
    META = 1 << 3
};

/**
 * @brief Combines two sets of shortcut modifiers.
 * @param first First set of modifiers.
 * @param second Second set of modifiers.
 * @return The union of both sets.
 */
[[nodiscard]] constexpr ShortcutModifier operator|(
    ShortcutModifier first,
    ShortcutModifier second) noexcept {
    return static_cast<ShortcutModifier>(
        static_cast<unsigned>(first) | static_cast<unsigned>(second));
}

/**
 * @brief Tests whether a modifier is present in a set.
 * @param modifiers Set to test.
 * @param modifier Single modifier to find.
 * @return True when the requested modifier is present.
 */
[[nodiscard]] constexpr bool HasModifier(
    ShortcutModifier modifiers,
    ShortcutModifier modifier) noexcept {
    return (static_cast<unsigned>(modifiers) & static_cast<unsigned>(modifier)) != 0;
}

}  // namespace XOS::Platform

#endif  // NXR_PLATFORM_BACKEND_DESKTOP_SHORTCUT_KIND_H
