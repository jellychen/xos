/**
 * @file shell.h
 * @brief Declares shared native dialog and frame utilities.
 */

#ifndef XOS_SETUPMAN_WINDOWS_SHELL_H
#define XOS_SETUPMAN_WINDOWS_SHELL_H

#include "../paths.h"

#include <windows.h>

namespace XOS::SetupMan::Detail {

/**
 * @brief Repaint caption buttons on pointer transitions.
 * @param window Native button.
 * @param message Native message number.
 * @param word First message parameter.
 * @param data Second message parameter.
 * @param id Subclass id.
 * @param reference Tracking state.
 * @return Native button result.
 */
LRESULT CALLBACK
TrackCaption(HWND window, UINT message, WPARAM word, LPARAM data, UINT_PTR id, DWORD_PTR reference);

/**
 * @brief Choose a file or directory with the native shell dialog.
 * @param parent Owning window.
 * @param initial Initial folder or file.
 * @param title Localized title.
 * @param label Localized confirmation label.
 * @param pattern File filter, null to select directories.
 * @return Selected path, empty on cancellation.
 * @throws std::exception On shell errors.
 */
fs::path Pick(
    HWND            parent,
    const fs::path& initial,
    const wchar_t*  title,
    const wchar_t*  label,
    const wchar_t*  pattern);

/**
 * @brief Retain system shadows while replacing the non-client surface.
 * @param window Owning window.
 * @param useDark Request dark borders.
 */
void StyleFrame(HWND window, bool useDark);

}

#endif
