/**
 * @file system-support.h
 * @brief Declares the packed value support query.
 */

#ifndef XOS_VAL_SYSTEM_SUPPORT_H
#define XOS_VAL_SYSTEM_SUPPORT_H

#include <common/types/system-support.h>

namespace XOS::Val {

/**
 * @brief Query the packed value capabilities of the current system and build.
 * @details The query does not open devices or request permissions.
 * @return The component's system support level.
 */
[[nodiscard]] XOS::SystemSupport IsCurrentSystemSupported() noexcept;

}  // namespace XOS::Val

#endif  // XOS_VAL_SYSTEM_SUPPORT_H
