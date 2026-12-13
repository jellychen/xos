/**
 * @file notes.cc
 * @brief Graphical editing and durable saving of a small text file.
 */

#include "user/desktop/notes.h"

#include "user/include/errno.h"
#include "user/include/fcntl.h"
#include "user/include/stdio.h"
#include "user/include/unistd.h"

namespace XOS::MiniOS::User {

namespace {

/*
 * Keep input bounded and reserve the staging name for an exclusive create.
 */
constexpr char        kPath[]      = "/notes.txt";
constexpr char        kTemporary[] = "/.minios-notes.tmp";
constinit char        g_text[1025]{};
constinit size_t      g_length   = 0;
constinit bool        g_loaded   = false;
constinit bool        g_dirty    = false;
constinit bool        g_editable = true;
constinit const char* g_status   = "Ctrl+S to save";

}  // namespace

/**
 * @brief Loads the persisted note once, preserving subsequent in-memory edits.
 */
void OpenNotes() noexcept {
    if (g_loaded) {
        return;
    }
    g_loaded     = true;
    const int fd = open(kPath, O_RDONLY);
    if (fd < 0) {
        if (errno != ENOENT) {
            g_editable = false;
            g_status   = "Unable to open notes.txt";
        }
        return;
    }

    const ssize_t length = read(fd, g_text, sizeof(g_text) - 1);
    char          extra;
    const ssize_t tail = length >= 0 ? read(fd, &extra, 1) : -1;
    static_cast<void>(close(fd));
    if (length < 0 || tail != 0) {
        g_text[0]  = '\0';
        g_editable = false;
        g_status   = "Unable to read notes.txt or file is too long";
        return;
    }
    for (ssize_t index = 0; index < length; ++index) {
        const unsigned char character = g_text[index];
        if (character != '\n' && (character < ' ' || character > '~')) {
            g_text[0]  = '\0';
            g_editable = false;
            g_status   = "notes.txt is not plain ASCII text";
            return;
        }
    }
    g_length         = length;
    g_text[g_length] = '\0';
}

/**
 * @brief Tests whether notes differ from the last successful save.
 */
bool NotesDirty() noexcept {
    return g_dirty;
}

/**
 * @brief Publishes a complete replacement only after writing every byte.
 */
void SaveNotes() noexcept {
    if (!g_dirty) {
        return;
    }

    const int fd = open(kTemporary, O_WRONLY | O_CREAT | O_EXCL, 0644);
    if (fd < 0) {
        g_status = "Unable to create a temporary file";
        return;
    }
    size_t offset = 0;
    while (offset < g_length) {
        const ssize_t written = write(fd, g_text + offset, g_length - offset);
        if (written <= 0) {
            break;
        }
        offset += written;
    }

    const bool replaced = offset == g_length && rename(kTemporary, kPath) == 0;
    const bool synced   = replaced && fsync(fd) == 0;
    const bool closed   = close(fd) == 0;
    if (!replaced) {
        static_cast<void>(unlink(kTemporary));
    }
    g_dirty  = !synced || !closed;
    g_status = g_dirty ? "Save failed. Ctrl+S to retry" : "Saved /notes.txt";
}

/**
 * @brief Edits the end of the note while maintaining its NUL terminator.
 * @param character Printable byte, LF or backspace.
 * @return True when editor contents or status changed.
 */
bool TypeNote(char character) noexcept {
    if (!g_editable) {
        return false;
    }
    if (character == '\b') {
        if (g_length == 0) {
            return false;
        }
        --g_length;
    } else {
        if (character == '\0') {
            return false;
        }
        if (g_length == sizeof(g_text) - 1) {
            g_status = "Note limit reached. Remove text to continue";
            return true;
        }
        g_text[g_length++] = character;
    }
    g_text[g_length] = '\0';
    g_dirty          = true;
    g_status         = "Unsaved changes";
    return true;
}

/**
 * @brief Anchors the Save action to the notes toolbar.
 * @param bounds Content rectangle.
 * @return Screen-space button geometry.
 */
Rect NotesSaveBounds(Rect bounds) noexcept {
    return {bounds.x_ + bounds.width_ - 83, bounds.y_ + 9, 69, 26};
}

/**
 * @brief Renders the filename, edit buffer, insertion caret and save status.
 * @param target Current output strip.
 * @param bounds Notes content area.
 * @param focused Whether the notes window owns keyboard input.
 */
void PaintNotes(const Surface& target, Rect bounds, bool focused) noexcept {
    target.Fill({bounds.x_, bounds.y_, bounds.width_, 44}, kPanel);
    target.DrawText(
        "/notes.txt", bounds.x_ + 17, bounds.y_ + 18, bounds.x_ + bounds.width_ - 90, kInk);
    PaintButton(target, NotesSaveBounds(bounds), "Save", g_dirty);
    target.Fill({bounds.x_ + 15, bounds.y_ + 55, bounds.width_ - 30, bounds.height_ - 95}, kPanel);
    PaintParagraph(
        target,
        {bounds.x_ + 26, bounds.y_ + 64, bounds.width_ - 54, bounds.height_ - 113},
        g_text,
        true,
        focused && g_editable);
    target.DrawText(
        g_status,
        bounds.x_ + 17,
        bounds.y_ + bounds.height_ - 25,
        bounds.x_ + bounds.width_ - 17,
        kSecondary);
}

}  // namespace XOS::MiniOS::User
