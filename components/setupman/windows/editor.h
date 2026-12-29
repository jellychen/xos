/**
 * @file editor.h
 * @brief Declares native input method handling for Unicode path and name editors.
 */

#ifndef XOS_SETUPMAN_WINDOWS_EDITOR_H
#define XOS_SETUPMAN_WINDOWS_EDITOR_H

#include <windows.h>

namespace XOS::SetupMan::Detail {

/**
 * @brief Track composition state without replacing Windows text processing.
 * @param editor Native single-line EDIT owned by the window.
 * @throws std::exception When subclass registration fails.
 */
void ObserveEditor(HWND editor);

/**
 * @brief Let the active input method handle keys before dialog navigation.
 * @param message Pending message borrowed from the UI thread.
 * @return True for keys that must bypass dialog shortcuts.
 */
[[nodiscard]] bool IsInputMethodKey(const MSG& message) noexcept;

}

#endif
