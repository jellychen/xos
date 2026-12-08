/**
 * @file notes.h
 * @brief Bounded plain-text editor backed by the MiniOS filesystem.
 */

#ifndef MINIOS_USER_DESKTOP_NOTES_H
#define MINIOS_USER_DESKTOP_NOTES_H

#include "user/desktop/palette.h"

namespace XOS::MiniOS::User {

/**
 * @brief Loads an existing note the first time its window opens.
 */
void OpenNotes() noexcept;

/**
 * @brief Reports whether leaving the desktop would discard an edit.
 */
[[nodiscard]] bool NotesDirty() noexcept;

/**
 * @brief Saves the note using file replacement and fsync.
 */
void SaveNotes() noexcept;

/**
 * @brief Edits the notes at their insertion point.
 * @param character Printable ASCII, newline or backspace.
 * @return True when the notes changed or hit their size limit.
 */
[[nodiscard]] bool TypeNote(char character) noexcept;

/**
 * @brief Returns the Save action's bounds.
 * @param bounds Notes content area below the window title.
 * @return Screen coordinates of its button.
 */
[[nodiscard]] Rect NotesSaveBounds(Rect bounds) noexcept;

/**
 * @brief Draws the notes contents and the action state.
 * @param target Output strip.
 * @param bounds Notes window content rectangle.
 * @param focused Whether to show the caret.
 */
void PaintNotes(const Surface& target, Rect bounds, bool focused) noexcept;

}  // namespace XOS::MiniOS::User

#endif
