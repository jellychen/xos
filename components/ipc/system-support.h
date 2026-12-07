/**
 * @file system-support.h
 * @brief Declares the local IPC support query.
 */

#ifndef XOS_IPC_SYSTEM_SUPPORT_H
#define XOS_IPC_SYSTEM_SUPPORT_H

#include <common/types/system-support.h>

namespace XOS::Ipc {

/**
 * @brief Query the local IPC capabilities of the current system and build.
 * @details The query does not open devices or request permissions.
 * @return The component's system support level.
 */
[[nodiscard]] XOS::SystemSupport IsCurrentSystemSupported() noexcept;

}  // namespace XOS::Ipc

#endif  // XOS_IPC_SYSTEM_SUPPORT_H
