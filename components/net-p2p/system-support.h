/**
 * @file system-support.h
 * @brief Declares the peer-to-peer networking support query.
 */

#ifndef XOS_NET_P2P_SYSTEM_SUPPORT_H
#define XOS_NET_P2P_SYSTEM_SUPPORT_H

#include "common/types/system-support.h"

namespace XOS::NetP2p {

/**
 * @brief Query the peer-to-peer networking capabilities of the current system and build.
 * @details The query does not open devices or request permissions.
 * @return The component's system support level.
 */
[[nodiscard]] XOS::SystemSupport IsCurrentSystemSupported() noexcept;

}  // namespace XOS::NetP2p

#endif  // XOS_NET_P2P_SYSTEM_SUPPORT_H
