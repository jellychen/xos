/**
 * @file win32-character-input.h
 * @brief Decodes the character messages delivered to a Unicode Win32 window.
 */

#ifndef NXR_UI_BACKEND_PLATFORM_WINDOWS_WIN32_CHARACTER_INPUT_H
#define NXR_UI_BACKEND_PLATFORM_WINDOWS_WIN32_CHARACTER_INPUT_H

#include <windows.h>

#include <string>

namespace XOS::UI::Detail {

/**
 * @brief Assemble text while keeping incomplete UTF-16 pairs in their original message stream.
 */
class Win32CharacterInput final {
public:

    /**
     * @brief Decode one character message.
     * @param message WM_CHAR, WM_IME_CHAR or WM_UNICHAR, after any capability probe.
     * @param value Native UTF-16 code unit or UTF-32 scalar.
     * @return Complete printable text, or empty while waiting for a pair or discarding a value.
     */
    [[nodiscard]] std::u16string Consume(UINT message, WPARAM value);

    /**
     * @brief Discard an unfinished character when the editor or input sequence changes.
     */
    void Reset() noexcept;

private:

    /**
     * @brief Leading surrogate of an unfinished character, or zero.
     */
    char16_t high_surrogate_ = 0;

    /**
     * @brief Native message kind that supplied the leading surrogate.
     */
    UINT source_ = 0;
};

}

#endif
