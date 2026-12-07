/**
 * @file session-bus.h
 * @brief Opens an independently owned local desktop session-bus connection.
 */

#ifndef NXR_PLATFORM_BACKEND_LINUX_SESSION_BUS_H
#define NXR_PLATFORM_BACKEND_LINUX_SESSION_BUS_H

#if defined(NXR_PLATFORM_HAS_SYSTEM_TRAY)

#include "../../result.h"

#include <gio/gio.h>

#include <memory>

namespace XOS::Platform::Internal {

/**
 * @brief Owns a GDBus connection reference.
 */
using SessionBus = std::unique_ptr<GDBusConnection, decltype(&g_object_unref)>;

/**
 * @brief Opens a private connection to the current user's local Unix session bus.
 * @param dispatchContext Context that receives connection notices, or null for a private probe.
 * @param cancellable Optional token shared with the caller to interrupt authentication. A timed-out
 * connection also cancels this token.
 * @return An owning connection or an availability error.
 */
Result<SessionBus> OpenLocalSessionBus(
    GMainContext* dispatchContext = nullptr,
    GCancellable* cancellable     = nullptr);

}  // namespace XOS::Platform::Internal

#endif  // NXR_PLATFORM_HAS_SYSTEM_TRAY
#endif  // NXR_PLATFORM_BACKEND_LINUX_SESSION_BUS_H
