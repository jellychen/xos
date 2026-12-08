/**
 * @file system-support.h
 * @brief Reports the default location capabilities compiled into the library.
 */

#ifndef XOS_LOCATION_SYSTEM_SUPPORT_H
#define XOS_LOCATION_SYSTEM_SUPPORT_H

#include "common/types/system-support.h"

namespace XOS::Location {

/**
 * @brief Query which location capabilities the current build provides.
 * @details This query neither contacts a service nor requests permission.
 * @return SUPPORTED for a native backend, PARTIALLY_SUPPORTED for browser or external sources.
 */
[[nodiscard]] XOS::SystemSupport IsCurrentSystemSupported() noexcept;

}  // namespace XOS::Location

#endif  // XOS_LOCATION_SYSTEM_SUPPORT_H
