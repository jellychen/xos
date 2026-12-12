/**
 * @file system-support.h
 * @brief Declares the user interface support query.
 */

#ifndef XOS_UI_SYSTEM_SUPPORT_H
#define XOS_UI_SYSTEM_SUPPORT_H

#include "common/types/system-support.h"

namespace XOS::UI {

/**
 * @brief Query the user interface capabilities of the current system and build.
 * @details The query does not open devices or request permissions.
 * @return The component's system support level.
 */
[[nodiscard]] XOS::SystemSupport IsCurrentSystemSupported() noexcept;

/**
 * @brief Check whether VideoView is compiled and has an AV backend.
 * @return Unsupported on targets without a desktop UI or when video is disabled.
 * Otherwise returns the support level of the linked AV implementation.
 */
[[nodiscard]] SystemSupport IsVideoViewSupported() noexcept;

}  // namespace XOS::UI

#endif  // XOS_UI_SYSTEM_SUPPORT_H
