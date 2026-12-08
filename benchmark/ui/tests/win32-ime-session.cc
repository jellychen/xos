/**
 * @file win32-ime-session.cc
 * @brief Verifies the ownership transitions used by the Win32 input method adapter.
 */

#include "ui/platform/backend/windows/win32-ime-session.h"

namespace XOS::UI {

/**
 * @brief Exercise composition retirement, resumption and reentrant dispatch generations.
 * @return True when an old stream stays retired until a new IME gesture begins.
 */
bool CheckWin32ImeSession() {
    Detail::Win32ImeSession session;
    const auto              initial = session.GetGeneration();
    session.RetireEditor();
    if (!session.AcceptsText() || session.GetGeneration() == initial) {
        return false;
    }
    session.Begin();
    const auto composing = session.GetGeneration();
    session.ObserveText();
    if (!session.AcceptsText() || session.GetGeneration() != composing) {
        return false;
    }
    session.RetireEditor();
    session.RetireEditor();
    if (session.AcceptsText() || session.GetGeneration() == composing) {
        return false;
    }
    session.OnImeKey();
    if (!session.AcceptsText()) {
        return false;
    }
    session.ObserveText();
    session.RetireEditor();
    if (session.AcceptsText()) {
        return false;
    }
    session.Begin();
    const auto resumed = session.GetGeneration();
    session.Begin();
    return session.AcceptsText() && session.GetGeneration() != resumed;
}

}
