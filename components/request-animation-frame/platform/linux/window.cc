/**
 * @file window.cc
 * @brief Resolve mapped top-level windows without trusting foreign pointers.
 */

#include "window.h"

namespace XOS::Animation::Detail {

/**
 * @brief Resolve the desktop primary, falling back to the first output on compositors
 * that do not publish a primary designation.
 * @param connection Borrowed display connection or null when not initialized.
 * @return Borrowed output or null on an empty desktop.
 */
[[nodiscard]] GdkMonitor* PrimaryMonitor(GdkDisplay* connection) {
    if (!connection || !gdk_display_get_n_monitors(connection)) {
        return nullptr;
    }
    auto* primary = gdk_display_get_primary_monitor(connection);
    return primary ? primary : gdk_display_get_monitor(connection, 0);
}

/**
 * @brief Validate a native handle by identity before dereferencing it.
 * @param window Borrowed GtkWindow pointer or null for the active mapped window.
 * @param primaryOnly Require a surface on the primary output of the default connection.
 * @return A borrowed top-level widget or null for foreign or stale handles.
 */
[[nodiscard]] GtkWidget* ResolveWindow(void* window, bool primaryOnly) {
    /*
     * GTK owns each item. Release only the list nodes even when the active window is found.
     */
    GList*     windows  = gtk_window_list_toplevels();
    GtkWidget* selected = nullptr;
    for (auto* node = windows; node; node = node->next) {
        if (window && node->data != window) {
            continue;
        }
        if (gtk_widget_get_mapped(GTK_WIDGET(node->data))) {
            /*
             * A GTK tick belongs to a surface. Never substitute a focused secondary
             * surface when the application specifically requested the primary clock.
             */
            if (primaryOnly) {
                auto* surface    = gtk_widget_get_window(GTK_WIDGET(node->data));
                auto* connection = gdk_display_get_default();
                if (!surface || !connection || gdk_window_get_display(surface) != connection ||
                    gdk_display_get_monitor_at_window(connection, surface) !=
                        PrimaryMonitor(connection)) {
                    continue;
                }
            }
            selected = GTK_WIDGET(node->data);
            if (gtk_window_is_active(GTK_WINDOW(selected))) {
                break;
            }
        }
    }
    g_list_free(windows);

    return selected;
}

}
