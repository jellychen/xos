/**
 * @file system-support.h
 * @brief Declares the global input hook support query.
 */

#ifndef NXR_HOOKER_SYSTEM_SUPPORT_H
#define NXR_HOOKER_SYSTEM_SUPPORT_H

#include <common/types/system-support.h>

namespace XOS::Hooker {

/**
 * @brief Query the input observation capabilities of the current platform and build.
 * @details An X11-only build provides partial support because capture requires an X11 session.
 *          The query does not install hooks, open a display, or check runtime permissions.
 * @return The component's system support level.
 */
[[nodiscard]] XOS::SystemSupport IsCurrentSystemSupported() noexcept;

}  // namespace XOS::Hooker

#endif  // NXR_HOOKER_SYSTEM_SUPPORT_H
