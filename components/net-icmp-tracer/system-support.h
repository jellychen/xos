/**
 * @file system-support.h
 * @brief Declares the ICMP route tracing support query.
 */

#ifndef XOS_NET_ICMP_TRACER_SYSTEM_SUPPORT_H
#define XOS_NET_ICMP_TRACER_SYSTEM_SUPPORT_H

#include <common/types/system-support.h>

namespace XOS::NetIcmpTracer {

/**
 * @brief Query the ICMP route tracing capabilities of the current system and build.
 * @details The query does not open devices or request permissions.
 * @return The component's system support level.
 */
[[nodiscard]] XOS::SystemSupport IsCurrentSystemSupported() noexcept;

}  // namespace XOS::NetIcmpTracer

#endif  // XOS_NET_ICMP_TRACER_SYSTEM_SUPPORT_H
