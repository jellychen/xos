/**
 * @file files.h
 * @brief Read-only graphical browser for the MiniOS filesystem.
 */

#ifndef MINIOS_USER_DESKTOP_FILES_H
#define MINIOS_USER_DESKTOP_FILES_H

#include "user/desktop/palette.h"

namespace XOS::MiniOS::User {

/**
 * @brief Reads the current directory and refreshes its list.
 */
void RefreshFiles() noexcept;

/**
 * @brief Paints the file browser and selected file preview.
 * @param target Clipped output strip.
 * @param bounds Content area under the window title.
 */
void PaintFiles(const Surface& target, Rect bounds) noexcept;

/**
 * @brief Opens a selected row or executes a browser toolbar action.
 * @param bounds Browser content area.
 * @param x Pointer X coordinate.
 * @param y Pointer Y coordinate.
 * @return True when the view changed.
 */
[[nodiscard]] bool ClickFiles(Rect bounds, int x, int y) noexcept;

/**
 * @brief Handles selection, directory traversal and return to the parent by keyboard.
 * @param code VirtIO input key code.
 * @return True when the view changed.
 */
[[nodiscard]] bool KeyFiles(uint16_t code) noexcept;

}  // namespace XOS::MiniOS::User

#endif
