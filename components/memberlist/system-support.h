/**
 * @file system-support.h
 * @brief Declares the memberlist platform support query.
 */

#ifndef XOS_MEMBERLIST_SYSTEM_SUPPORT_H
#define XOS_MEMBERLIST_SYSTEM_SUPPORT_H

#include "common/types/system-support.h"

namespace XOS::Memberlist {

/**
 * @brief Reports the networking capabilities of the selected backend.
 * @details This query opens no sockets and asks for no system permissions.
 * @return SUPPORTED for native UDP/TCP, or PARTIALLY_SUPPORTED when a transport is needed.
 */
[[nodiscard]] XOS::SystemSupport IsCurrentSystemSupported() noexcept;

}  // namespace XOS::Memberlist

#endif  // XOS_MEMBERLIST_SYSTEM_SUPPORT_H
