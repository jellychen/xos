/**
 * @file system-support.h
 * @brief Declares the networking support query.
 */

#ifndef XOS_NET_SYSTEM_SUPPORT_H
#define XOS_NET_SYSTEM_SUPPORT_H

#include <common/types/system-support.h>

namespace Net {

/**
 * @brief Query the networking capabilities of the current system and build.
 * @details The query does not open devices or request permissions.
 * @return The component's system support level.
 */
[[nodiscard]] XOS::SystemSupport IsCurrentSystemSupported() noexcept;

}  // namespace Net

#endif  // XOS_NET_SYSTEM_SUPPORT_H
