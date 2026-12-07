/**
 * @file system-support.h
 * @brief Declares the platform services support query.
 */

#ifndef XOS_PLATFORM_SYSTEM_SUPPORT_H
#define XOS_PLATFORM_SYSTEM_SUPPORT_H

#include <common/types/system-support.h>

namespace XOS::Platform {

/**
 * @brief Query the platform services capabilities of the current system and build.
 * @details The query does not open devices or request permissions.
 * @return The component's system support level.
 */
[[nodiscard]] XOS::SystemSupport IsCurrentSystemSupported() noexcept;

}  // namespace XOS::Platform

#endif  // XOS_PLATFORM_SYSTEM_SUPPORT_H
