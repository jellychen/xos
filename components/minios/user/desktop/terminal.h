/**
 * @file terminal.h
 * @brief Desktop terminal connected to an independent shell process.
 */

#ifndef MINIOS_USER_DESKTOP_TERMINAL_H
#define MINIOS_USER_DESKTOP_TERMINAL_H

#include <stddef.h>

#include "user/desktop/palette.h"

namespace XOS::MiniOS::User {

/**
 * @brief Maximum concurrently open tabs in one terminal window.
 */
constexpr unsigned kTerminalTabs = 3;

/**
 * @brief Starts a new shell on a pseudoterminal.
 */
void OpenTerminal() noexcept;

/**
 * @brief Closes the terminal and terminates and collects the shell session.
 */
void CloseTerminal() noexcept;

/**
 * @brief Starts and selects another independent shell tab.
 * @return True if a tab was added.
 */
[[nodiscard]] bool NewTerminalTab() noexcept;

/**
 * @brief Closes the selected shell tab and selects an adjacent one.
 * @return True if the window has a remaining tab.
 */
[[nodiscard]] bool CloseTerminalTab() noexcept;

/**
 * @brief Selects an adjacent tab, wrapping at the ends.
 * @param previous True to select the tab to the left.
 * @return True when the selection changed.
 */
[[nodiscard]] bool SwitchTerminalTab(bool previous) noexcept;

/**
 * @brief Moves the active transcript by one page.
 * @param older True to move toward earlier output.
 * @return True when the transcript view moved.
 */
[[nodiscard]] bool ScrollTerminal(bool older) noexcept;

/**
 * @brief Lists all tab PTY masters so any session can wake the compositor.
 * @param descriptors Receives the live file descriptors.
 * @return Number of descriptors written.
 */
[[nodiscard]] unsigned TerminalOutputs(int (&descriptors)[kTerminalTabs]) noexcept;

/**
 * @brief Drains a bounded amount of output from each tab without waiting.
 * @param bounds Terminal content rectangle.
 * @return Screen rectangle changed by output or an empty rectangle.
 */
[[nodiscard]] Rect PumpTerminal(Rect bounds) noexcept;

/**
 * @brief Forwards a printable byte, nonprinting line control or EOF to the shell.
 * @param character Keyboard byte, including terminal control characters.
 * @return True when the view or status changed.
 */
[[nodiscard]] bool TypeTerminal(char character) noexcept;

/**
 * @brief Forwards an encoded navigation key to the active PTY.
 * @param sequence Terminal input bytes.
 * @param length Byte count.
 * @return True when input returned the viewport to the live output.
 */
[[nodiscard]] bool SendTerminalKey(const char* sequence, size_t length) noexcept;

/**
 * @brief Applies a pointer click within the terminal tabs or add button.
 * @param frame Terminal window rectangle.
 * @param x Pointer abscissa in screen coordinates.
 * @param y Pointer ordinate in screen coordinates.
 * @return True when a tab control handled the click.
 */
[[nodiscard]] bool ClickTerminalTabs(Rect frame, int x, int y) noexcept;

/**
 * @brief Draws the tab strip in the terminal window title bar.
 * @param target Damage strip.
 * @param frame Terminal window rectangle.
 */
void PaintTerminalTabs(const Surface& target, Rect frame) noexcept;

/**
 * @brief Draws the transcript and a status line in the given content area.
 * @param target Damage strip.
 * @param bounds Terminal content rectangle.
 * @param focused Whether the active insertion cursor should be visible.
 */
void PaintTerminal(const Surface& target, Rect bounds, bool focused) noexcept;

}  // namespace XOS::MiniOS::User

#endif
