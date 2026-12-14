/**
 * @file screens.h
 * @brief Display and native window operations.
 * @details A window is a borrowed top-level application window on its UI thread.
 * Pass HWND directly on Windows, (__bridge void*) of NSWindow* or UIWindow* on Apple
 * systems and a mapped GtkWindow* on GTK 3. Never pass an address of a handle, a
 * renderer, an X11 numeric ID or a Wayland surface. No call transfers ownership.
 * GetWindowDisplay with null selects the primary monitor. Window placement and
 * IsWindowOnPrimaryDisplay with null operate on the default application window.
 */

#ifndef XOS_RAF_SCREENS_H
#define XOS_RAF_SCREENS_H

#include "display.h"

#include <vector>

namespace XOS::Animation {

/**
 * @brief Operation outcome for the current backend and session.
 */
enum class DisplayStatus {
    /**
     * @brief Operation accepted.
     */
    OK,

    /**
     * @brief Missing platform capability.
     */
    UNSUPPORTED,

    /**
     * @brief No matching resource.
     */
    NOT_FOUND,

    /**
     * @brief Invalid input.
     */
    INVALID_ARGUMENT,

    /**
     * @brief Native call failed.
     */
    FAILED,
};

/**
 * @brief Find the application window on the UI thread.
 * @param window Receives the active application window on success. Use only on the
 * owning thread and before destruction. Pass the result explicitly to follow focus
 * at registration time instead of using the primary display.
 * @return OK, NOT_FOUND when no window exists, or UNSUPPORTED.
 */
[[nodiscard]] DisplayStatus GetDefaultWindow(void*& window);

/**
 * @brief Snapshot connected displays on the UI thread.
 * @param displays Receives the owned snapshot on success.
 * @return OK, NOT_FOUND for no outputs, or a platform error.
 */
[[nodiscard]] DisplayStatus EnumerateDisplays(std::vector<Display>& displays);

/**
 * @brief Resolve the output containing the window on the UI thread.
 * @param display Receives current output properties on success.
 * @param window Borrowed native window or null to query the primary display.
 * @return OK, NOT_FOUND for missing resources, or a platform error.
 */
[[nodiscard]] DisplayStatus GetWindowDisplay(Display& display, void* window = nullptr);

/**
 * @brief Ask the desktop to center a normal window on an output on the UI thread.
 * @param id Current display identifier from EnumerateDisplays.
 * @param window Borrowed native window to move or null for the active application window.
 * @return OK when submitted, NOT_FOUND for missing resources, or a platform error.
 */
[[nodiscard]] DisplayStatus MoveWindowToDisplay(DisplayId id, void* window = nullptr);

/**
 * @brief Read the current primary output on the UI thread without requiring a window.
 * @param display Receives geometry, scale and refresh information on success.
 * @return OK, NOT_FOUND if no primary output exists, or a platform error.
 */
[[nodiscard]] inline DisplayStatus GetPrimaryDisplay(Display& display) {
    return GetWindowDisplay(display, nullptr);
}

/**
 * @brief Check which monitor the desktop assigns to a window on the UI thread.
 * @param onPrimary Receives true for the primary monitor or false for another monitor.
 * Unchanged on failure. A spanning window follows the platform's output selection.
 * @param window Borrowed native window or null to inspect the default application window.
 * @return OK on a successful query, NOT_FOUND for a missing window, or a platform error.
 */
[[nodiscard]] inline DisplayStatus IsWindowOnPrimaryDisplay(
    bool& onPrimary,
    void* window = nullptr) {
    /*
     * Resolve the window first. A null GetWindowDisplay query would always select primary.
     */
    if (!window) {
        const auto status = GetDefaultWindow(window);
        if (status != DisplayStatus::OK) {
            return status;
        }
    }

    /*
     * Use the primary flag from the same snapshot to avoid a second topology lookup.
     */
    Display    current;
    const auto status = GetWindowDisplay(current, window);
    if (status == DisplayStatus::OK) {
        onPrimary = current.primary_;
    }
    return status;
}

/**
 * @brief Ask the desktop to center a normal window on the current primary display.
 * @param window Borrowed native window or null to move the default application window.
 * @return OK when submitted, UNSUPPORTED if placement is unavailable, or a platform error.
 */
[[nodiscard]] inline DisplayStatus MoveWindowToPrimaryDisplay(void* window = nullptr) {
    /*
     * Resolve the current identifier on every call because the primary output can change.
     */
    Display    primary;
    const auto status = GetPrimaryDisplay(primary);
    if (status != DisplayStatus::OK) {
        return status;
    }
    return MoveWindowToDisplay(primary.id_, window);
}

}

#endif
