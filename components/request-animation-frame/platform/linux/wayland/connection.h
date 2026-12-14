/**
 * @file connection.h
 * @brief Wayland connection validation.
 */

#ifndef XOS_RAF_PLATFORM_LINUX_WAYLAND_CONNECTION_H
#define XOS_RAF_PLATFORM_LINUX_WAYLAND_CONNECTION_H

#include <gdk/gdk.h>

namespace XOS::Animation::Detail {

/**
 * @brief Match a live GDK connection without inspecting session environment variables.
 * @param connection Borrowed display or null.
 * @return True only for the corresponding window protocol.
 */
[[nodiscard]] bool IsWayland(GdkDisplay* connection) noexcept;

}

#endif
