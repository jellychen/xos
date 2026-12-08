/**
 * @file system-support.h
 * @brief Declares the event bus support query.
 */

#ifndef XOS_SUBSCRIBER_SYSTEM_SUPPORT_H
#define XOS_SUBSCRIBER_SYSTEM_SUPPORT_H

#include "common/types/system-support.h"

namespace XOS::Subscriber {

/**
 * @brief Query the event bus capabilities of the current system and build.
 * @details The query does not open devices or request permissions.
 * @return The component's system support level.
 */
[[nodiscard]] XOS::SystemSupport IsCurrentSystemSupported() noexcept;

}  // namespace XOS::Subscriber

#endif  // XOS_SUBSCRIBER_SYSTEM_SUPPORT_H
