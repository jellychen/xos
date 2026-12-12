/**
 * @file system-support.h
 * @brief Declares the dynamic loading support query.
 */

#ifndef XOS_DLL_SYSTEM_SUPPORT_H
#define XOS_DLL_SYSTEM_SUPPORT_H

#include "common/types/system-support.h"

namespace XOS::Dll {

/**
 * @brief Query native module loading separately from export enumeration.
 * @return True when the backend provides image loading and named symbol lookup.
 */
[[nodiscard]] bool SupportsDynamicLoading() noexcept;

/**
 * @brief Query the dynamic loading capabilities of the current system and build.
 * @details The query does not open devices or request permissions.
 * @return The component's system support level.
 */
[[nodiscard]] XOS::SystemSupport IsCurrentSystemSupported() noexcept;

}  // namespace XOS::Dll

#endif  // XOS_DLL_SYSTEM_SUPPORT_H
