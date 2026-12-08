/**
 * @file system-support.h
 * @brief Declares the OS operations support query.
 */

#ifndef XOS_OS_SYSTEM_SUPPORT_H
#define XOS_OS_SYSTEM_SUPPORT_H

#include "common/types/system-support.h"

namespace XOS::OS {

/**
 * @brief Query the OS operations capabilities of the current system and build.
 * @details The query does not open devices or request permissions.
 * @return The component's system support level.
 */
[[nodiscard]] XOS::SystemSupport IsCurrentSystemSupported() noexcept;

}  // namespace XOS::OS

#endif  // XOS_OS_SYSTEM_SUPPORT_H
