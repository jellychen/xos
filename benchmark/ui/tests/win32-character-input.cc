/**
 * @file win32-character-input.cc
 * @brief Verifies the character stream used by the Win32 window procedure.
 */

#include "ui/platform/backend/windows/win32-character-input.h"

namespace XOS::UI {

/**
 * @brief Verify surrogate boundaries and UTF-32 messages.
 * @return True when every message produces exactly its intended UTF-16 text.
 */
bool CheckWin32CharacterInput() {
    Detail::Win32CharacterInput input;
    constexpr WPARAM kHigh = 0xd83d;
    constexpr WPARAM kLow  = 0xde00;
    if (input.Consume(WM_CHAR, u'X') != u"X" || !input.Consume(WM_CHAR, kHigh).empty() ||
        input.Consume(WM_CHAR, kLow) != u"\U0001f600" ||
        !input.Consume(WM_CHAR, kHigh).empty() || !input.Consume(WM_IME_CHAR, kLow).empty()) {
        return false;
    }
    if (!input.Consume(WM_CHAR, kHigh).empty() || !input.Consume(WM_CHAR, u'\t').empty() ||
        !input.Consume(WM_CHAR, kLow).empty() || !input.Consume(WM_IME_CHAR, kHigh).empty() ||
        input.Consume(WM_IME_CHAR, kLow) != u"\U0001f600" ||
        !input.Consume(WM_CHAR, 0x10041).empty() || !input.Consume(WM_UNICHAR, 0x110000).empty() ||
        !input.Consume(WM_UNICHAR, kHigh).empty()) {
        return false;
    }
    if (!input.Consume(WM_CHAR, kHigh).empty() ||
        input.Consume(WM_UNICHAR, 0x1f642) != u"\U0001f642" ||
        !input.Consume(WM_CHAR, kLow).empty() || !input.Consume(WM_IME_CHAR, kHigh).empty()) {
        return false;
    }
    input.Reset();
    return input.Consume(WM_IME_CHAR, kLow).empty();
}

}
