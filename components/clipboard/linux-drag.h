/**
 * @file linux-drag.h
 * @brief Connects a GTK host window to the system's native clipboard drag protocol.
 */

#ifndef XOS_CLIPBOARD_LINUX_DRAG_H
#define XOS_CLIPBOARD_LINUX_DRAG_H

#include "clipboard.h"

#include <gtk/gtk.h>

#include <functional>

namespace XOS::Clipboard {

/**
 * @brief Bind the active GTK display before the first clipboard request from a worker.
 * @details Call on the GTK thread after the display opens. Any clipboard operation on the GTK
 *          thread also binds it. Worker requests require the host to run the default GLib loop.
 * @return Success, not_connected when there is no display, or operation_not_permitted.
 */
[[nodiscard]] std::error_code InitializeGtkClipboard() noexcept;

/**
 * @brief Handles the selected drop format and local drop position on the host UI thread.
 * @details Return true if the data was accepted. The data is borrowed during the callback.
 */
using DropHandler = std::function<bool(const Data&, double, double, GdkDragAction)>;

/**
 * @brief Attach a native drag source to the widget's pointer gestures.
 * @param widget Borrowed GTK source widget in the host UI loop.
 * @param data Borrowed representations copied into the controller.
 * @param actions Drop actions permitted by the application.
 * @return Borrowed controller retained by the widget, or null for an empty item.
 */
[[nodiscard]] GtkDragSource*
RegisterDragSource(GtkWidget* widget, const Data& data, GdkDragAction actions = GDK_ACTION_COPY);

/**
 * @brief Attach a native receiver for the given formats, in preference order.
 * @param widget Borrowed GTK target widget in the host UI loop.
 * @param formats MIME names copied by the receiver, strongest preference first.
 * @param handler Callback moved into the controller.
 * @param actions Drop actions accepted by the application.
 * @return Borrowed controller retained by the widget, or null for invalid input.
 */
[[nodiscard]] GtkDropTargetAsync* RegisterDropTarget(
    GtkWidget*                        widget,
    std::span<const std::string_view> formats,
    DropHandler                       handler,
    GdkDragAction                     actions = GDK_ACTION_COPY);

}  // namespace XOS::Clipboard

#endif  // XOS_CLIPBOARD_LINUX_DRAG_H
