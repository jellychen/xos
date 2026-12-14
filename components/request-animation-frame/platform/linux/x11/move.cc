/**
 * @file move.cc
 * @brief Restrict global placement to X11 windows.
 */

#include "../../../screens.h"
#include "../window.h"
#include "connection.h"

namespace XOS::Animation {

/**
 * @brief Ask the desktop to center a normal window on an output on the UI thread.
 * @param id Current display identifier from EnumerateDisplays.
 * @param window Borrowed native window to move or null for the active application window.
 * @return OK when submitted, NOT_FOUND for missing resources, or a platform error.
 */
[[nodiscard]] DisplayStatus MoveWindowToDisplay(DisplayId id, void* window) {
    window = Detail::ResolveWindow(window);
    if (!window) {
        return DisplayStatus::NOT_FOUND;
    }
    auto* connection = gtk_widget_get_display(GTK_WIDGET(window));
    if (!Detail::IsX11(connection)) {
        return DisplayStatus::UNSUPPORTED;
    }
    for (int i = 0; i < gdk_display_get_n_monitors(connection); ++i) {
        auto* monitor = gdk_display_get_monitor(connection, i);
        if (reinterpret_cast<DisplayId>(monitor) == id) {
            GdkRectangle area{};
            int          width = 0, height = 0;
            gdk_monitor_get_workarea(monitor, &area);
            gtk_window_get_size(GTK_WINDOW(window), &width, &height);
            gtk_window_move(
                GTK_WINDOW(window),
                area.x + (area.width - width) / 2,
                area.y + (area.height - height) / 2);
            return DisplayStatus::OK;
        }
    }
    return DisplayStatus::NOT_FOUND;
}

}
