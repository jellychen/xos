/**
 * @file connection.cc
 * @brief Wayland backend selection.
 */

#include "connection.h"

#ifdef GDK_WINDOWING_WAYLAND
#include <gdk/gdkwayland.h>
#endif

namespace XOS::Animation::Detail {

/**
 * @brief Match a live GDK connection without inspecting session environment variables.
 * @param connection Borrowed display or null.
 * @return True only for the corresponding window protocol.
 */
[[nodiscard]] bool IsWayland(GdkDisplay* connection) noexcept {
#ifdef GDK_WINDOWING_WAYLAND
    return connection && GDK_IS_WAYLAND_DISPLAY(connection);
#else
    (void)connection;
    return false;
#endif
}

}
