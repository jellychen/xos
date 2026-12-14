/**
 * @file window.h
 * @brief GTK window identity validation.
 */

#ifndef XOS_RAF_PLATFORM_LINUX_WINDOW_H
#define XOS_RAF_PLATFORM_LINUX_WINDOW_H

#include <gtk/gtk.h>

namespace XOS::Animation::Detail {

/**
 * @brief Resolve the desktop primary, falling back to the first output on compositors
 * that do not publish a primary designation.
 * @param connection Borrowed display connection or null when not initialized.
 * @return Borrowed output or null on an empty desktop.
 */
[[nodiscard]] GdkMonitor* PrimaryMonitor(GdkDisplay* connection);

/**
 * @brief Validate a native handle by identity before dereferencing it.
 * @param window Borrowed GtkWindow pointer or null for the active mapped window.
 * @param primaryOnly Require a surface on the primary output of the default connection.
 * @return A borrowed top-level widget or null for foreign or stale handles.
 */
[[nodiscard]] GtkWidget* ResolveWindow(void* window, bool primaryOnly = false);

}

#endif
