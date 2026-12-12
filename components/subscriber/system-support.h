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
 * @details A build without the required C++ runtime returns UNSUPPORTED. Its buses ignore
 *          events and return inactive tokens. Private-memory WebAssembly supports delivery
 *          and reentrancy on the calling thread without a worker runtime.
 * @return The component's system support level.
 */
[[nodiscard]] XOS::SystemSupport IsCurrentSystemSupported() noexcept;

}  // namespace XOS::Subscriber

#endif  // XOS_SUBSCRIBER_SYSTEM_SUPPORT_H
