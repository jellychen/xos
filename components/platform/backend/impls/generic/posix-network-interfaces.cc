/**
 * @file posix-network-interfaces.cc
 * @brief Reads the local interface inventory provided by getifaddrs.
 */

#include "../../network-interface-native.h"
#include "../../backend-internal.h"

#if !defined(NXR_PLATFORM_GENERIC_ONLY) && !defined(__wasi__) && !defined(__EMSCRIPTEN__) && \
    __has_include(<ifaddrs.h>) && __has_include(<net/if.h>) && __has_include(<arpa/inet.h>) && \
    __has_include(<netinet/in.h>) && __has_include(<sys/socket.h>)
#define NXR_PLATFORM_HAS_GETIFADDRS

#include <sys/types.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <ifaddrs.h>
#include <net/if.h>

#if defined(__linux__)
#include <netpacket/packet.h>
#elif __has_include(<net/if_dl.h>) && (defined(__APPLE__) || defined(__FreeBSD__) || \
    defined(__NetBSD__) || defined(__OpenBSD__) || defined(__DragonFly__) || defined(__HAIKU__))
#define NXR_PLATFORM_HAS_LINK_ADDRESS
#include <net/if_dl.h>
#endif

#if defined(__APPLE__)
#include <TargetConditionals.h>
#endif

#include <cerrno>
#include <cstddef>
#include <map>
#include <memory>
#endif

namespace XOS::Platform::Internal {

#if defined(NXR_PLATFORM_HAS_GETIFADDRS)
namespace {

/**
 * @brief Counts a contiguous network mask's leading one bits.
 * @param mask Network-order mask bytes.
 * @return Prefix length or an empty value for a noncontiguous mask.
 */
std::optional<std::uint8_t> PrefixLength(std::span<const unsigned char> mask) {
    std::uint8_t length   = 0;
    bool         zeroSeen = false;
    for (const auto byte : mask) {
        for (unsigned bit = 0x80; bit != 0; bit >>= 1) {
            if ((byte & bit) == 0) {
                zeroSeen = true;
            } else if (zeroSeen) {
                return std::nullopt;
            } else {
                ++length;
            }
        }
    }
    return length;
}

/**
 * @brief Reads a native netmask, accounting for BSD's shortened sockaddr records.
 * @param mask Nullable sockaddr from the current interface address record.
 * @param family Expected IP family.
 * @param offset Byte offset of the address field in its sockaddr.
 * @param width Number of bytes in the address field.
 * @return Prefix length when the provider reports a contiguous mask.
 */
std::optional<std::uint8_t>
ReadPrefix(const sockaddr* mask, int family, std::size_t offset, std::size_t width) {
    if (!mask || (mask->sa_family != family && mask->sa_family != AF_UNSPEC)) {
        return std::nullopt;
    }
    const auto* bytes = reinterpret_cast<const unsigned char*>(mask);
#if defined(__APPLE__) || defined(__FreeBSD__) || defined(__NetBSD__) || defined(__OpenBSD__) || \
    defined(__DragonFly__) || defined(__HAIKU__)
    // Omitted trailing bytes in a compact mask are zero.
    const std::size_t size      = mask->sa_len;
    const auto        available = size > offset ? std::min(width, size - offset) : 0;
    return PrefixLength({available ? bytes + offset : bytes, available});
#else
    if (mask->sa_family != family) {
        return std::nullopt;
    }
    return PrefixLength({bytes + offset, width});
#endif
}

/**
 * @brief Copies one assigned IPv4 or IPv6 address and its native prefix and scope.
 * @param record Interface address record from getifaddrs.
 * @return Portable address or an empty value for unrelated address families.
 */
std::optional<IpAddress> ReadIpAddress(const ifaddrs& record) {
    const auto family = record.ifa_addr->sa_family;
    char       text[INET6_ADDRSTRLEN]{};
    if (family == AF_INET) {
        const auto* address = reinterpret_cast<const sockaddr_in*>(record.ifa_addr);
        if (!inet_ntop(family, &address->sin_addr, text, sizeof(text))) {
            return std::nullopt;
        }
        return IpAddress{
            .family_        = IpAddressFamily::IPV4,
            .address_       = text,
            .prefix_length_ = ReadPrefix(
                record.ifa_netmask, family, offsetof(sockaddr_in, sin_addr), sizeof(in_addr))};
    }
    if (family == AF_INET6) {
        const auto* address = reinterpret_cast<const sockaddr_in6*>(record.ifa_addr);
        if (!inet_ntop(family, &address->sin6_addr, text, sizeof(text))) {
            return std::nullopt;
        }
        return IpAddress{
            .family_        = IpAddressFamily::IPV6,
            .address_       = text,
            .prefix_length_ = ReadPrefix(
                record.ifa_netmask, family, offsetof(sockaddr_in6, sin6_addr), sizeof(in6_addr)),
            .scope_id_ =
                address->sin6_scope_id ? std::optional(address->sin6_scope_id) : std::nullopt};
    }
    return std::nullopt;
}

/**
 * @brief Reads the six-octet link address when the platform exposes one.
 * @param address Native link or protocol address record.
 * @return MAC address available to the current process, if any.
 */
std::optional<std::string> ReadMacAddress(const sockaddr& address) {
#if defined(__linux__)
    if (address.sa_family == AF_PACKET) {
        const auto& link = reinterpret_cast<const sockaddr_ll&>(address);
        if (link.sll_halen <= sizeof(link.sll_addr)) {
            return FormatMacAddress({link.sll_addr, link.sll_halen});
        }
    }
#elif defined(AF_LINK) && defined(NXR_PLATFORM_HAS_LINK_ADDRESS)
    if (address.sa_family == AF_LINK) {
        const auto& link   = reinterpret_cast<const sockaddr_dl&>(address);
        const auto  offset = offsetof(sockaddr_dl, sdl_data) + link.sdl_nlen;
        if (offset <= link.sdl_len && link.sdl_alen <= link.sdl_len - offset) {
            const auto* bytes  = reinterpret_cast<const unsigned char*>(&link) + offset;
            auto        result = FormatMacAddress({bytes, link.sdl_alen});
#if defined(__APPLE__) && !TARGET_OS_OSX
            if (result == "02:00:00:00:00:00") {
                return std::nullopt;
            }
#endif
            return result;
        }
    }
#else
    (void)address;
#endif
    return std::nullopt;
}

/**
 * @brief Groups per-address records into interfaces without performing network I/O.
 * @return Interface snapshot or an error from the current process environment.
 */
Result<NetworkInterfacesStatus> ReadPosixNetworkInterfaces() {
    ifaddrs* records = nullptr;
    if (getifaddrs(&records) != 0) {
        return FileError({errno, std::generic_category()});
    }
    const std::unique_ptr<ifaddrs, decltype(&freeifaddrs)> owned(records, freeifaddrs);
    NetworkInterfacesStatus                                snapshot;
    std::map<std::string, std::size_t, std::less<>>        indices;
    for (auto* record = records; record; record = record->ifa_next) {
        if (!record->ifa_name || !*record->ifa_name) {
            continue;
        }
        std::string name(record->ifa_name);
#if defined(__linux__)
        // Linux exposes IPv4 aliases such as eth0:1 as labels on the original interface.
        if (const auto label = name.find(':'); label != std::string::npos) {
            name.resize(label);
        }
#endif
        const auto [position, inserted] = indices.try_emplace(name, snapshot.interfaces_.size());
        if (inserted) {
            const auto index = if_nametoindex(name.c_str());
            snapshot.interfaces_.push_back(
                {.id_       = name,
                 .name_     = std::move(name),
                 .index_    = index ? std::optional<std::uint32_t>(index) : std::nullopt,
                 .up_       = (record->ifa_flags & IFF_UP) != 0,
                 .loopback_ = (record->ifa_flags & IFF_LOOPBACK) != 0});
        }
        if (!record->ifa_addr) {
            continue;
        }
        auto& entry = snapshot.interfaces_[position->second];
        if (auto address = ReadIpAddress(*record)) {
            entry.addresses_.push_back(std::move(*address));
        } else if (auto mac = ReadMacAddress(*record->ifa_addr)) {
            entry.mac_address_ = std::move(mac);
        }
    }
    return snapshot;
}

}  // namespace
#endif

/**
 * @brief Exposes the portable reader on targets with a native interface inventory.
 * @return Native read function or null when this target lacks getifaddrs.
 */
auto NativeNetworkInterfaceReader() -> Result<NetworkInterfacesStatus> (*)() {
#if defined(NXR_PLATFORM_HAS_GETIFADDRS)
    return ReadPosixNetworkInterfaces;
#else
    return nullptr;
#endif
}

}  // namespace XOS::Platform::Internal
