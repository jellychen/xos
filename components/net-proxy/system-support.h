/**
 * @file system-support.h
 * @brief Declares the system proxy and virtual network support query.
 */

#ifndef XOS_NET_PROXY_SYSTEM_SUPPORT_H
#define XOS_NET_PROXY_SYSTEM_SUPPORT_H

#include "common/types/system-support.h"

namespace XOS::NetProxy {

/**
 * @brief Query the system proxy and virtual network capabilities of the current system and build.
 * @details The query does not open devices or request permissions.
 * @return The component's system support level.
 */
[[nodiscard]] XOS::SystemSupport IsCurrentSystemSupported() noexcept;

}  // namespace XOS::NetProxy

#endif  // XOS_NET_PROXY_SYSTEM_SUPPORT_H
