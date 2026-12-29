/**
 * @file editor.cc
 * @brief Keeps dialog hotkeys out of native Windows IME composition.
 */

#include "editor.h"

#include "../paths.h"

#include <commctrl.h>
#include <imm.h>

namespace XOS::SetupMan::Detail {

namespace {

/**
 * @brief Subclass reference bits for active composition and open candidate lists.
 */
constexpr DWORD_PTR kComposing  = 1;
constexpr DWORD_PTR kCandidates = 2;

/**
 * @brief Observe composition lifetime and forward the text stream to the native editor.
 * @param editor Unicode edit control.
 * @param message Native message number.
 * @param word First message parameter.
 * @param data Second message parameter.
 * @param id Registration identifier.
 * @param flags Current state associated with this particular control.
 * @return Native result, or zero for a handled select-all command.
 */
LRESULT CALLBACK
Observe(HWND editor, UINT message, WPARAM word, LPARAM data, UINT_PTR id, DWORD_PTR flags) {
    /*
     * The native control owns preedit, caret positioning, reconversion and commit.
     * Never replay GCS_RESULTSTR as additional WM_CHAR messages.
     */
    auto next = flags;
    if (message == WM_IME_STARTCOMPOSITION) {
        next |= kComposing;
    } else if (
        message == WM_IME_ENDCOMPOSITION || message == WM_KILLFOCUS ||
        message == WM_INPUTLANGCHANGE) {
        next = 0;
    } else if (message == WM_IME_NOTIFY && word == IMN_OPENCANDIDATE) {
        next |= kCandidates;
    } else if (message == WM_IME_NOTIFY && word == IMN_CLOSECANDIDATE) {
        next &= ~kCandidates;
    } else if (message == WM_CHAR && word == 1 && !flags) {
        SendMessageW(editor, EM_SETSEL, 0, -1);
        return 0;
    } else if (message == WM_NCDESTROY) {
        RemoveWindowSubclass(editor, Observe, id);
    }
    if (next != flags) {
        SetWindowSubclass(editor, Observe, id, next);
    }
    return DefSubclassProc(editor, message, word, data);
}

}

/**
 * @brief Install a per-control observer with a lifetime tied to the edit window.
 * @param editor Native text editor on the calling UI thread.
 * @throws std::runtime_error On registration failure.
 */
void ObserveEditor(HWND editor) {
    Require(SetWindowSubclass(editor, Observe, 1, 0), "Cannot initialize the text editor");
}

/**
 * @brief Detect composing keys before Enter, Escape or Tab can trigger window actions.
 * @param message Current UI thread message.
 * @return True when translation and dispatch should go directly to the control.
 */
bool IsInputMethodKey(const MSG& message) noexcept {
    if (message.message != WM_KEYDOWN && message.message != WM_SYSKEYDOWN) {
        return false;
    }

    /*
     * Some IMEs consume VK_PROCESSKEY before announcing their composition state.
     */
    DWORD_PTR flags = 0;
    if (!GetWindowSubclass(message.hwnd, Observe, 1, &flags)) {
        return false;
    }
    if (flags || message.wParam == VK_PROCESSKEY || message.wParam == VK_PACKET) {
        return true;
    }

    /*
     * Query the input context only for dialog navigation keys. Release it on
     * the same thread without changing the user's active keyboard or language.
     */
    if (message.wParam != VK_RETURN && message.wParam != VK_ESCAPE && message.wParam != VK_TAB) {
        return false;
    }

    /*
     * An absent context indicates ordinary text entry without an IME.
     */
    const auto context = ImmGetContext(message.hwnd);
    if (!context) {
        return false;
    }
    const auto length = ImmGetCompositionStringW(context, GCS_COMPSTR, nullptr, 0);
    ImmReleaseContext(message.hwnd, context);
    return length > 0;
}

}
