/**
 * @file system-support.h
 * @brief Declares the link diagnostics support query.
 */

#ifndef XOS_LINK_PROBE_SYSTEM_SUPPORT_H
#define XOS_LINK_PROBE_SYSTEM_SUPPORT_H

#include <common/types/system-support.h>

namespace XOS::LinkProbe {

/**
 * @brief Query the link diagnostics capabilities of the current system and build.
 * @details The query does not open sockets. Runtime network permissions may vary.
 * @return The component's system support level.
 */
[[nodiscard]] SystemSupport IsCurrentSystemSupported() noexcept;

}  // namespace XOS::LinkProbe

#endif  // XOS_LINK_PROBE_SYSTEM_SUPPORT_H
