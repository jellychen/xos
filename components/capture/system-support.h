/**
 * @file system-support.h
 * @brief Declares the capture support query.
 */

#ifndef XOS_CAPTURE_SYSTEM_SUPPORT_H
#define XOS_CAPTURE_SYSTEM_SUPPORT_H

#include "common/types/system-support.h"

namespace XOS::Capture {

/**
 * @brief Query the capture capabilities of the current system and build.
 * @details The query does not open devices or request permissions.
 * @return The component's system support level.
 */
[[nodiscard]] XOS::SystemSupport IsCurrentSystemSupported() noexcept;

}  // namespace XOS::Capture

#endif  // XOS_CAPTURE_SYSTEM_SUPPORT_H
