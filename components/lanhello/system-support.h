/**
 * @file system-support.h
 * @brief Declares the LAN discovery support query.
 */

#ifndef XOS_LANHELLO_SYSTEM_SUPPORT_H
#define XOS_LANHELLO_SYSTEM_SUPPORT_H

#include "common/types/system-support.h"

namespace XOS::LanHello {

/**
 * @brief Query the LAN discovery capabilities of the current system and build.
 * @details The query does not open devices or request permissions.
 * @return The component's system support level.
 */
[[nodiscard]] XOS::SystemSupport IsCurrentSystemSupported() noexcept;

}  // namespace XOS::LanHello

#endif  // XOS_LANHELLO_SYSTEM_SUPPORT_H
