/**
 * @file system-support.h
 * @brief Declares the rendering support query.
 */

#ifndef XOS_NERION_SYSTEM_SUPPORT_H
#define XOS_NERION_SYSTEM_SUPPORT_H

#include "common/types/system-support.h"

namespace XOS::Nerion {

/**
 * @brief Query the rendering capabilities of the current system and build.
 * @details The query does not open devices or request permissions.
 * @return The component's system support level.
 */
[[nodiscard]] XOS::SystemSupport IsCurrentSystemSupported() noexcept;

}  // namespace XOS::Nerion

#endif  // XOS_NERION_SYSTEM_SUPPORT_H
