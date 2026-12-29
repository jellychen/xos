/**
 * @file win32-character-input.cc
 * @brief Converts Win32 character messages into complete UTF-16 text.
 */

#include "win32-character-input.h"

#include <utility>

namespace XOS::UI::Detail {

/**
 * @brief Decode one character without joining unrelated keyboard and IME messages.
 * @param message Native character message kind.
 * @param value Native UTF-16 code unit or UTF-32 scalar.
 * @return Printable UTF-16 text when the character is complete.
 */
std::u16string Win32CharacterInput::Consume(UINT message, WPARAM value) {
    const auto high   = std::exchange(high_surrogate_, 0);
    auto       scalar = value;
    if (message != WM_UNICHAR) {
        if (value > 0xffff) {
            return {};
        }
        if (value >= 0xd800 && value <= 0xdbff) {
            high_surrogate_ = static_cast<char16_t>(value);
            source_         = message;
            return {};
        }
        if (value >= 0xdc00 && value <= 0xdfff) {
            if (!high || source_ != message) {
                return {};
            }
            scalar = 0x10000 + ((high - 0xd800) << 10) + (value - 0xdc00);
        }
    }
    if (scalar < 32 || scalar == 127 || scalar > 0x10ffff ||
        (scalar >= 0xd800 && scalar <= 0xdfff)) {
        return {};
    }

    if (scalar <= 0xffff) {
        return std::u16string(1, static_cast<char16_t>(scalar));
    }
    scalar -= 0x10000;
    return {
        static_cast<char16_t>(0xd800 + (scalar >> 10)),
        static_cast<char16_t>(0xdc00 + (scalar & 0x3ff))};
}

/**
 * @brief Discard any pending leading surrogate.
 */
void Win32CharacterInput::Reset() noexcept {
    high_surrogate_ = 0;
}

}
