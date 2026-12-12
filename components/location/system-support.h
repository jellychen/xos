/**
 * @file system-support.h
 * @brief Reports the location capabilities of the default system backend.
 */

#ifndef XOS_LOCATION_SYSTEM_SUPPORT_H
#define XOS_LOCATION_SYSTEM_SUPPORT_H

#include "common/types/system-support.h"

namespace XOS::Location {

/**
 * @brief Check for a system location backend without requesting permission or a fix.
 * @details Custom providers and external GPS feeds do not affect system support.
 * @return SUPPORTED for native positioning, PARTIALLY_SUPPORTED for asynchronous browser
 *         positioning, or UNSUPPORTED when no system API is available.
 */
[[nodiscard]] XOS::SystemSupport IsCurrentSystemSupported() noexcept;

}  // namespace XOS::Location

#endif  // XOS_LOCATION_SYSTEM_SUPPORT_H
