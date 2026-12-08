/**
 * @file system-support.h
 * @brief Declares the read-only archive support query.
 */

#ifndef XOS_ROF_SYSTEM_SUPPORT_H
#define XOS_ROF_SYSTEM_SUPPORT_H

#include "common/types/system-support.h"

namespace XOS::Rof {

/**
 * @brief Query the read-only archive capabilities of the current system and build.
 * @details The query does not open devices or request permissions.
 * @return The component's system support level.
 */
[[nodiscard]] XOS::SystemSupport IsCurrentSystemSupported() noexcept;

}  // namespace XOS::Rof

#endif  // XOS_ROF_SYSTEM_SUPPORT_H
