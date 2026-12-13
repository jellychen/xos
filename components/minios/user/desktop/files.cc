/**
 * @file files.cc
 * @brief Graphical directory navigation and text preview using POSIX descriptors.
 */

#include "user/desktop/files.h"

#include "kernel/text.h"
#include "user/include/dirent.h"
#include "user/include/fcntl.h"
#include "user/include/unistd.h"

namespace XOS::MiniOS::User {

namespace {

using Detail::Contains;
using Detail::CopyText;
using Detail::MatchesText;

/*
 * A window presents fourteen rows; the remaining entries can be reached with arrow keys.
 */
constexpr int kRows           = 14;
constexpr int kMaximumEntries = 40;
constexpr int kRowHeight      = 23;
constexpr int kToolbar        = 44;

/**
 * @brief One entry copied from readdir before the directory stream advances.
 */
struct Entry {
    /**
     * @brief Stored file basename.
     */
    char name_[32];

    /**
     * @brief Whether clicking the entry can enter another directory.
     */
    bool directory_;
};

/*
 * State belongs to the user process and reflects the POSIX namespace.
 */
constinit char        g_path[128] = "/";
constinit char        g_preview[769]{};
constinit Entry       g_entries[kMaximumEntries]{};
constinit int         g_count    = 0;
constinit int         g_selected = -1;
constinit int         g_first    = 0;
constinit const char* g_message  = nullptr;

/**
 * @brief Constructs a child pathname without truncating a component.
 * @param name Basename selected in the current directory.
 * @param path Scratch path with the namespace's supported capacity.
 * @return True if the whole path fits.
 */
bool ChildPath(const char* name, char (&path)[128]) noexcept {
    size_t length = 0;
    for (; g_path[length] != '\0'; ++length) {
        path[length] = g_path[length];
    }
    if (length != 1 && length < sizeof(path) - 1) {
        path[length++] = '/';
    }
    while (*name != '\0' && length < sizeof(path) - 1) {
        path[length++] = *name++;
    }
    path[length] = '\0';
    return *name == '\0';
}

/**
 * @brief Loads a bounded preview using the process filesystem interfaces.
 * @param name Basename of the selected regular file.
 */
void PreviewFile(const char* name) noexcept {
    char path[128];
    if (!ChildPath(name, path)) {
        g_message = "Path is too long";
        return;
    }

    const int fd = open(path, O_RDONLY);
    if (fd < 0) {
        g_message = "Unable to open file";
        return;
    }

    const ssize_t bytes = read(fd, g_preview, sizeof(g_preview) - 1);
    static_cast<void>(close(fd));
    if (bytes <= 0) {
        g_message = bytes == 0 ? "Empty file" : "Unable to read file";
        return;
    }
    for (ssize_t index = 0; index < bytes; ++index) {
        const unsigned char byte = g_preview[index];
        if (byte == '\r' || byte == '\t') {
            g_preview[index] = ' ';
        } else if (byte != '\n' && (byte < ' ' || byte > '~')) {
            g_message = "Binary file";
            return;
        }
    }
    g_preview[bytes] = '\0';
}

/**
 * @brief Selects a row, adjusts the viewport and loads its preview.
 * @param index Valid directory entry index.
 */
void Select(int index) noexcept {
    g_selected = index;
    if (index < g_first) {
        g_first = index;
    } else if (index >= g_first + kRows) {
        g_first = index - kRows + 1;
    }
    g_message    = nullptr;
    g_preview[0] = '\0';
    if (!g_entries[index].directory_) {
        PreviewFile(g_entries[index].name_);
    }
}

/**
 * @brief Enters the currently selected folder.
 * @return True if the location changed.
 */
bool Enter() noexcept {
    if (g_selected < 0 || !g_entries[g_selected].directory_) {
        return false;
    }
    char path[128];
    if (!ChildPath(g_entries[g_selected].name_, path)) {
        g_message = "Path is too long";
        return true;
    }
    CopyText(g_path, path);
    RefreshFiles();
    return true;
}

/**
 * @brief Returns to the parent directory while staying inside the root.
 * @return True when the current path changed.
 */
bool Up() noexcept {
    if (g_path[1] == '\0') {
        return false;
    }
    char* slash = g_path;
    for (char* cursor = g_path + 1; *cursor != '\0'; ++cursor) {
        if (*cursor == '/') {
            slash = cursor;
        }
    }
    slash[slash == g_path ? 1 : 0] = '\0';
    RefreshFiles();
    return true;
}

}  // namespace

/**
 * @brief Reloads the mounted directory using the POSIX directory iterator.
 */
void RefreshFiles() noexcept {
    g_count        = 0;
    g_first        = 0;
    g_selected     = -1;
    g_preview[0]   = '\0';
    g_message      = nullptr;
    DIR* directory = opendir(g_path);
    if (directory == nullptr) {
        g_message = "Unable to read directory";
        return;
    }
    while (g_count < kMaximumEntries) {
        const dirent* file = readdir(directory);
        if (file == nullptr) {
            break;
        }
        if (MatchesText(file->d_name, ".") || MatchesText(file->d_name, "..")) {
            continue;
        }
        Entry& entry = g_entries[g_count++];
        CopyText(entry.name_, file->d_name);
        entry.directory_ = file->d_type == DT_DIR;
    }
    static_cast<void>(closedir(directory));
}

/**
 * @brief Renders the path bar, selectable file rows and preview pane.
 * @param target Output strip.
 * @param bounds Browser content box.
 */
void PaintFiles(const Surface& target, Rect bounds) noexcept {
    const Rect up{bounds.x_ + 13, bounds.y_ + 9, 66, 26};
    const Rect open{bounds.x_ + bounds.width_ - 84, bounds.y_ + 9, 72, 26};
    target.Fill({bounds.x_, bounds.y_, bounds.width_, kToolbar}, kPanel);
    if (g_path[1] != '\0') {
        PaintButton(target, up, "Up", false);
    }
    target.DrawText(
        g_path, bounds.x_ + (g_path[1] == '\0' ? 15 : 94), bounds.y_ + 16, open.x_ - 10, kInk);
    if (g_selected >= 0 && g_entries[g_selected].directory_) {
        PaintButton(target, open, "Open", true);
    }

    const int start   = bounds.y_ + kToolbar + 25;
    const int divider = bounds.x_ + 218;
    const int right   = bounds.x_ + bounds.width_;
    target.Fill({divider, bounds.y_ + kToolbar, 1, bounds.height_ - kToolbar}, kBorder);
    target.DrawText("Name", bounds.x_ + 15, start - 17, divider, kSecondary);
    target.DrawText("Preview", divider + 17, start - 17, right - 12, kSecondary);
    for (int row = 0; row < kRows && row + g_first < g_count; ++row) {
        const int index = row + g_first;
        const int y     = start + row * kRowHeight;
        if (index == g_selected) {
            target.Fill({bounds.x_ + 6, y, 206, kRowHeight - 2}, kHighlight);
        }
        if (g_entries[index].directory_) {
            target.Fill({bounds.x_ + 15, y + 8, 12, 8}, kAccent);
            target.Fill({bounds.x_ + 15, y + 6, 6, 2}, kAccent);
        } else {
            target.Fill({bounds.x_ + 17, y + 6, 8, 10}, kBorder);
        }
        target.DrawText(g_entries[index].name_, bounds.x_ + 36, y + 6, divider - 10, kInk);
    }

    const char* title = g_message;
    if (title == nullptr && g_selected < 0) {
        title = g_count == 0 ? "This folder is empty" : "Select a file to preview";
    } else if (title == nullptr && g_entries[g_selected].directory_) {
        title = "Open the selected folder";
    }
    if (title != nullptr) {
        target.DrawText(title, divider + 17, start + 7, right - 12, kSecondary);
    } else {
        PaintParagraph(
            target,
            {divider + 17, start + 2, right - divider - 34, bounds.height_ - kToolbar - 37},
            g_preview,
            false,
            false);
    }
}

/**
 * @brief Applies pointer actions within the browser view.
 * @param bounds Window content rectangle.
 * @param x Pointer screen X.
 * @param y Pointer screen Y.
 * @return True if the view needs repainting.
 */
bool ClickFiles(Rect bounds, int x, int y) noexcept {
    if (Contains({bounds.x_ + 13, bounds.y_ + 9, 66, 26}, x, y)) {
        return Up();
    }
    if (Contains({bounds.x_ + bounds.width_ - 84, bounds.y_ + 9, 72, 26}, x, y)) {
        return Enter();
    }

    const int start = bounds.y_ + kToolbar + 25;
    if (!Contains({bounds.x_, start, 218, kRowHeight * kRows}, x, y)) {
        return false;
    }

    const int index = (y - start) / kRowHeight + g_first;
    if (index >= g_count) {
        return false;
    }
    if (index == g_selected && g_entries[index].directory_) {
        return Enter();
    }
    Select(index);
    return true;
}

/**
 * @brief Moves selection or opens a directory from the keyboard.
 * @param code VirtIO input key code.
 * @return True if the view changed.
 */
bool KeyFiles(uint16_t code) noexcept {
    if (code == 28) {
        return Enter();
    }
    if (code == 14) {
        return Up();
    }
    if (code == 108 && g_selected + 1 < g_count) {
        Select(g_selected + 1);
        return true;
    }
    if (code == 103 && g_selected > 0) {
        Select(g_selected - 1);
        return true;
    }

    return false;
}

}  // namespace XOS::MiniOS::User
