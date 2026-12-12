/**
 * @file posix-interfaces.h
 * @brief Share POSIX interface declarations and link flags with the target SDK check.
 */

#ifndef XOS_LANHELLO_POSIX_INTERFACES_H
#define XOS_LANHELLO_POSIX_INTERFACES_H

#include <arpa/inet.h>
#include <net/if.h>

#if __has_include(<ifaddrs.h>)
#include <ifaddrs.h>
#define XOS_LANHELLO_HAS_IFADDRS
#elif defined(__HAIKU__) && __has_include(<bsd/ifaddrs.h>)
#include <bsd/ifaddrs.h>
#define XOS_LANHELLO_HAS_IFADDRS
#endif

namespace XOS::LanHello::Detail {

#if defined(XOS_LANHELLO_HAS_IFADDRS)
/**
 * @brief Select multicast interfaces with a live link. Haiku reports link state as IFF_LINK.
 */
#if defined(__HAIKU__)
inline constexpr unsigned kRequiredInterfaceFlags = IFF_UP | IFF_LINK | IFF_MULTICAST;
#else
inline constexpr unsigned kRequiredInterfaceFlags = IFF_UP | IFF_RUNNING | IFF_MULTICAST;
#endif
#endif

}  // namespace XOS::LanHello::Detail

#endif  // XOS_LANHELLO_POSIX_INTERFACES_H
