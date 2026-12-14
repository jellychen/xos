/**
 * @file connection.cc
 * @brief X11 backend selection.
 */

#include "connection.h"

#ifdef GDK_WINDOWING_X11
#include <gdk/gdkx.h>
#endif

namespace XOS::Animation::Detail {

/**
 * @brief Match a live GDK connection without inspecting session environment variables.
 * @param connection Borrowed display or null.
 * @return True only for the corresponding window protocol.
 */
[[nodiscard]] bool IsX11(GdkDisplay* connection) noexcept {
#ifdef GDK_WINDOWING_X11
    return connection && GDK_IS_X11_DISPLAY(connection);
#else
    (void)connection;
    return false;
#endif
}

}
