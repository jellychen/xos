/**
 * @file win32-drag.h
 * @brief Makes a native Win32 window a drag source or drop destination.
 */

#ifndef XOS_CLIPBOARD_WIN32_DRAG_H
#define XOS_CLIPBOARD_WIN32_DRAG_H

#include "clipboard.h"

#include <windows.h>
#include <oleidl.h>

#include <functional>
#include <memory>

namespace XOS::Clipboard {

/**
 * @brief Delivers dropped data, screen position and the selected native drop effect.
 * @details Data is valid during the call. Return true after accepting the operation.
 */
using DropHandler = std::function<bool(const Data&, POINTL, DWORD)>;

/**
 * @brief Start an OLE drag on the UI thread handling the left-button gesture.
 * @param data Borrowed clipboard data prepared before the drag begins.
 * @param effects Allowed OLE drop effects.
 * @return Selected native effect, or DROPEFFECT_NONE after cancellation or failure.
 */
[[nodiscard]] DWORD BeginDrag(const Data& data, DWORD effects = DROPEFFECT_COPY);

/**
 * @brief Register a drop receiver on a Win32 window.
 * @param window Valid target HWND on the calling UI thread.
 * @param handler Handler moved into the native receiver.
 * @return Registration lease. It can be released from any thread. Cleanup runs on the native
 *         window thread, and a callback already in progress may finish.
 */
[[nodiscard]] std::shared_ptr<void> RegisterDropTarget(HWND window, DropHandler handler);

}  // namespace XOS::Clipboard

#endif  // XOS_CLIPBOARD_WIN32_DRAG_H
