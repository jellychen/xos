/**
 * @file interface.cc
 * @brief Interface enumeration through POSIX or the Windows IP Helper API.
 */

#include "interface.h"

#include <algorithm>
#include <cerrno>
#include <cstddef>
#include <cstring>
#include <memory>
#include <string_view>
#include <system_error>
#include <tuple>
#include <type_traits>
#include <utility>

#ifdef _WIN32
#include <iphlpapi.h>
#else
#include <arpa/inet.h>
#include <net/if.h>
#if __has_include(<ifaddrs.h>)
#include <ifaddrs.h>
#define XOS_LANHELLO_HAS_IFADDRS
#endif
#endif

#if defined(__ANDROID__) && __ANDROID_API__ < 24
#include <dlfcn.h>
#endif

namespace XOS::LanHello::Detail {
namespace {

#if defined(XOS_LANHELLO_HAS_IFADDRS)
/**
 * @brief Resolve the POSIX interface enumeration functions for this runtime.
 * @return Enumeration and release functions, possibly null on older Android releases.
 */
auto AddressListFunctions() noexcept {
#if defined(__ANDROID__) && __ANDROID_API__ < 24
    using List    = int (*)(ifaddrs**);
    using Release = void (*)(ifaddrs*);
    // A binary built for API 21 can run on API 24 or later where these symbols exist.
    static const std::pair functions{
        reinterpret_cast<List>(dlsym(RTLD_DEFAULT, "getifaddrs")),
        reinterpret_cast<Release>(dlsym(RTLD_DEFAULT, "freeifaddrs"))};
    return functions;
#else
    return std::pair{&getifaddrs, &freeifaddrs};
#endif
}

/**
 * @brief Read interface flags from either an inline field or a platform-owned pointer.
 * @param flags Field supplied by the platform's interface inventory.
 * @return Available flags, or zero when the inventory has no flags for the link.
 */
template <typename Flags>
auto InterfaceFlags(Flags flags) noexcept {
    if constexpr (std::is_pointer_v<Flags>) {
        return flags ? *flags : 0u;
    } else {
        return flags;
    }
}
#endif

#if defined(_WIN32) || defined(XOS_LANHELLO_HAS_IFADDRS)
/**
 * @brief Copy an address into an interface snapshot.
 * @param interfaces Snapshot to append to.
 * @param index Local interface index.
 * @param address Address returned by the OS.
 */
void AddInterface(std::vector<Interface>& interfaces, unsigned index, const sockaddr* address) {
    // Exclude interfaces without a usable IPv4 or IPv6 address.
    if (address == nullptr || index == 0) {
        return;
    }
    Interface entry{index};
    if (address->sa_family == AF_INET) {
        const auto& ipv4 = *reinterpret_cast<const sockaddr_in*>(address);
        if (ipv4.sin_addr.s_addr == 0) {
            return;
        }
        std::memcpy(&entry.address_, address, sizeof(ipv4));
    } else if (address->sa_family == AF_INET6) {
        const auto& ipv6 = *reinterpret_cast<const sockaddr_in6*>(address);
        if (IN6_IS_ADDR_UNSPECIFIED(&ipv6.sin6_addr) || IN6_IS_ADDR_MULTICAST(&ipv6.sin6_addr)) {
            return;
        }
        std::memcpy(&entry.address_, address, sizeof(ipv6));
    } else {
        return;
    }
    interfaces.push_back(entry);
}

/**
 * @brief Select a deterministic address for a link, preferring IPv6 link-local addresses.
 * @param entry Interface to rank.
 * @return Family, interface index, preference and bytes for comparison.
 */
auto InterfaceKey(const Interface& entry) noexcept {
    if (entry.address_.ss_family == AF_INET) {
        const auto& ipv4 = reinterpret_cast<const sockaddr_in&>(entry.address_);
        return std::tuple{
            AF_INET,
            entry.index_,
            0,
            std::string_view(reinterpret_cast<const char*>(&ipv4.sin_addr), 4)};
    }
    const auto& ipv6 = reinterpret_cast<const sockaddr_in6&>(entry.address_);
    return std::tuple{
        AF_INET6,
        entry.index_,
        IN6_IS_ADDR_LINKLOCAL(&ipv6.sin6_addr) ? 0 : 1,
        std::string_view(reinterpret_cast<const char*>(&ipv6.sin6_addr), 16)};
}
#endif

}  // namespace

/**
 * @brief Detect the interface enumeration API without touching the network.
 * @return False only when the required runtime functions are missing.
 */
bool HasInterfaceEnumeration() noexcept {
#if defined(_WIN32)
    return true;
#elif !defined(XOS_LANHELLO_HAS_IFADDRS)
    return false;
#elif defined(__ANDROID__) && __ANDROID_API__ < 24
    const auto [list, release] = AddressListFunctions();
    return list != nullptr && release != nullptr;
#else
    return true;
#endif
}

/**
 * @brief Collect and normalize addresses on multicast-capable, non-loopback interfaces.
 * @return One address per family and link.
 * @throws std::system_error If the operating system cannot list interfaces.
 */
std::vector<Interface> GetInterfaces() {
#if !defined(_WIN32) && !defined(XOS_LANHELLO_HAS_IFADDRS)
    throw std::system_error(
        std::make_error_code(std::errc::operation_not_supported),
        "LanHello: interface enumeration unavailable");
#else
    std::vector<Interface> interfaces;
#ifdef _WIN32
    // Retry if the adapter inventory changes while IP Helper sizes the buffer.
    ULONG                         size = 15000;
    std::vector<std::max_align_t> storage;
    PIP_ADAPTER_ADDRESSES         adapters = nullptr;
    ULONG                         status   = ERROR_BUFFER_OVERFLOW;
    for (int attempt = 0; attempt < 3 && status == ERROR_BUFFER_OVERFLOW; ++attempt) {
        storage.resize((size + sizeof(std::max_align_t) - 1) / sizeof(std::max_align_t));
        adapters = reinterpret_cast<PIP_ADAPTER_ADDRESSES>(storage.data());
        status   = GetAdaptersAddresses(
            AF_UNSPEC,
            GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER,
            nullptr,
            adapters,
            &size);
    }
    if (status == ERROR_NO_DATA) {
        return interfaces;
    }
    if (status == ERROR_NOT_SUPPORTED) {
        throw std::system_error(
            std::make_error_code(std::errc::operation_not_supported),
            "LanHello: GetAdaptersAddresses");
    }
    if (status != NO_ERROR) {
        throw std::system_error(
            static_cast<int>(status), std::system_category(), "LanHello: GetAdaptersAddresses");
    }
    for (auto* adapter = adapters; adapter; adapter = adapter->Next) {
        if (adapter->OperStatus != IfOperStatusUp || adapter->IfType == IF_TYPE_SOFTWARE_LOOPBACK ||
            (adapter->Flags & IP_ADAPTER_NO_MULTICAST)) {
            continue;
        }
        for (auto* entry = adapter->FirstUnicastAddress; entry; entry = entry->Next) {
            const auto* address = entry->Address.lpSockaddr;
            if (address && (entry->DadState == IpDadStatePreferred ||
                            entry->DadState == IpDadStateDeprecated)) {
                AddInterface(
                    interfaces,
                    address->sa_family == AF_INET6 ? adapter->Ipv6IfIndex : adapter->IfIndex,
                    address);
            }
        }
    }
#else
    // Scope guards release the platform list even when the output vector cannot grow.
    const auto [listAddresses, releaseAddresses] = AddressListFunctions();
    if (!HasInterfaceEnumeration()) {
        throw std::system_error(
            std::make_error_code(std::errc::operation_not_supported),
            "LanHello: interface enumeration unavailable");
    }
    ifaddrs* addresses = nullptr;
    if (const auto status = listAddresses(&addresses); status != 0) {
        const std::error_code error(status > 0 ? status : errno, std::generic_category());
        throw std::system_error(
            error == std::errc::function_not_supported
                ? std::make_error_code(std::errc::operation_not_supported)
                : error,
            "LanHello: getifaddrs");
    }
    const std::unique_ptr<ifaddrs, decltype(releaseAddresses)> list(addresses, releaseAddresses);
    for (const auto* entry = list.get(); entry; entry = entry->ifa_next) {
        constexpr unsigned kRequired = IFF_UP | IFF_RUNNING | IFF_MULTICAST;
        if ((InterfaceFlags(entry->ifa_flags) & (kRequired | IFF_LOOPBACK)) == kRequired) {
            AddInterface(interfaces, if_nametoindex(entry->ifa_name), entry->ifa_addr);
        }
    }
#endif
    std::sort(
        interfaces.begin(), interfaces.end(), [](const Interface& left, const Interface& right) {
            return InterfaceKey(left) < InterfaceKey(right);
        });
    interfaces.erase(
        std::unique(
            interfaces.begin(),
            interfaces.end(),
            [](const Interface& left, const Interface& right) {
                return left.address_.ss_family == right.address_.ss_family &&
                       left.index_ == right.index_;
            }),
        interfaces.end());
    return interfaces;
#endif
}

/**
 * @brief Keep active memberships if an interface inventory refresh fails.
 * @param hasTransport Whether a multicast socket can continue serving requests.
 * @return Fresh interface inventory, or no update.
 * @throws std::system_error If enumeration fails before a transport is available.
 */
std::optional<std::vector<Interface>> ReadInterfaceUpdate(bool hasTransport) {
    try {
        return GetInterfaces();
    } catch (const std::system_error&) {
        if (!hasTransport) {
            throw;
        }
        return std::nullopt;
    }
}

/**
 * @brief Check the selected source addresses and interface indexes for changes.
 * @param left Previous snapshot.
 * @param right Current snapshot.
 * @return True when no transport change is needed.
 */
bool SameInterfaces(
    const std::vector<Interface>& left,
    const std::vector<Interface>& right) noexcept {
    return std::equal(
        left.begin(),
        left.end(),
        right.begin(),
        right.end(),
        [](const Interface& first, const Interface& second) {
            return InterfaceKey(first) == InterfaceKey(second);
        });
}

/**
 * @brief Convert an A or AAAA record to a locally usable numeric address.
 * @param bytes Four or sixteen address bytes in network order.
 * @param scope Index of the receiving link for an IPv6 link-local address.
 * @return Address with a zone when needed, or empty when unusable.
 */
std::string FormatAddress(std::string_view bytes, unsigned scope) {
    char text[INET6_ADDRSTRLEN]{};
    if (bytes.size() == 4) {
        in_addr address{};
        std::memcpy(&address, bytes.data(), bytes.size());
        const auto host = ntohl(address.s_addr);
        if (host == 0 || (host >> 24) == 127 || (host >> 28) >= 14) {
            return {};
        }
        return inet_ntop(AF_INET, &address, text, sizeof(text)) ? text : "";
    }
    if (bytes.size() != 16) {
        return {};
    }
    in6_addr address{};
    std::memcpy(&address, bytes.data(), bytes.size());
    const bool linkLocal = IN6_IS_ADDR_LINKLOCAL(&address);
    if ((linkLocal && scope == 0) || IN6_IS_ADDR_UNSPECIFIED(&address) ||
        IN6_IS_ADDR_LOOPBACK(&address) || IN6_IS_ADDR_MULTICAST(&address) ||
        IN6_IS_ADDR_V4MAPPED(&address) || !inet_ntop(AF_INET6, &address, text, sizeof(text))) {
        return {};
    }
    return linkLocal ? std::string(text) + "%" + std::to_string(scope) : text;
}

}  // namespace XOS::LanHello::Detail
