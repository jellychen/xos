/**
 * @file status-notifier-menu.h
 * @brief Exposes immutable tray actions through the desktop D-Bus menu protocol.
 */

#ifndef NXR_PLATFORM_BACKEND_LINUX_STATUS_NOTIFIER_MENU_H
#define NXR_PLATFORM_BACKEND_LINUX_STATUS_NOTIFIER_MENU_H

#if defined(NXR_PLATFORM_HAS_SYSTEM_TRAY)

#include "../../desktop/tray-event.h"
#include "../../desktop/tray-menu-item.h"

#include <gio/gio.h>

#include <span>
#include <string_view>

namespace XOS::Platform::Internal {

/**
 * @brief Encodes the immutable menu revision and tree for a desktop layout request.
 * @param items Menu items in display order.
 * @param id Requested root or action ID.
 * @param depth Maximum recursion depth, with -1 selecting the entire layout.
 * @param names Requested properties, or an empty string array for all properties.
 * @return Floating D-Bus reply tuple, or null for an invalid ID or depth.
 */
GVariant* BuildStatusNotifierMenuLayout(
    std::span<const TrayMenuItem> items,
    gint32                        id,
    gint32                        depth,
    GVariant*                     names);

/**
 * @brief Handles a query or action on the exported tray menu.
 * @param method D-Bus menu method name.
 * @param parameters Borrowed D-Bus input tuple.
 * @param invocation Native invocation receiving the result or error.
 * @param items Immutable menu options in display order.
 * @param signal Worker callback for an enabled action selected by the user.
 */
void HandleStatusNotifierMenuMethod(
    std::string_view              method,
    GVariant*                     parameters,
    GDBusMethodInvocation*        invocation,
    std::span<const TrayMenuItem> items,
    const TrayCallback&           signal);

/**
 * @brief Reads a property of the exported D-Bus menu.
 * @param name Property name requested by a desktop.
 * @return A floating variant for the property or null when the property is unknown.
 */
GVariant* ReadStatusNotifierMenuProperty(std::string_view name);

}  // namespace XOS::Platform::Internal

#endif  // NXR_PLATFORM_HAS_SYSTEM_TRAY
#endif  // NXR_PLATFORM_BACKEND_LINUX_STATUS_NOTIFIER_MENU_H
