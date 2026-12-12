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
 * @return SUPPORTED for both direct operations, PARTIALLY_SUPPORTED for one direct operation
 *         or descriptor adoption alone, and UNSUPPORTED for a portable packet wrapper only.
 */
[[nodiscard]] XOS::SystemSupport IsCurrentSystemSupported() noexcept;

}  // namespace XOS::NetProxy

#endif  // XOS_NET_PROXY_SYSTEM_SUPPORT_H
