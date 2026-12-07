/**
 * @file node.cc
 * @brief Selects and caches an RFC UUID node identifier.
 */

#include "uuid.h"
#include "bytes.h"
#include "../functional/scope-exit.h"
#include "../numerics/secure-random.h"
#include "../thread/scoped-blocking-call.h"

#include <atomic>
#include <bit>
#include <vector>

#ifdef _WIN32
#include <winsock2.h>
#include <iphlpapi.h>
#include <windows.h>
#elif (                                                                                        \
    defined(__linux__) || defined(__APPLE__) || defined(__FreeBSD__) || defined(__NetBSD__) || \
    defined(__OpenBSD__) || defined(__DragonFly__)) &&                                         \
    (!defined(__ANDROID__) || __ANDROID_API__ >= 24)
#define COMMON_HAS_UUID_INTERFACES
#include <ifaddrs.h>
#include <net/if.h>
#ifdef __linux__
#include <netpacket/packet.h>
#else
#include <net/if_dl.h>
#endif
#endif

namespace XOS::Common {
namespace {

/**
 * @brief Validate a hardware candidate and prefer a universally administered address.
 * @param address Borrowed six-byte Ethernet address.
 * @param local In/out candidate receiving a usable local address.
 * @return Global node value or zero if another candidate is needed.
 */
[[maybe_unused]] std::uint64_t Consider(
    std::span<const std::uint8_t, 6> address,
    std::uint64_t&                   local) noexcept {
    const auto value = Detail::ReadUuidField(address);
    if (value == 0 || (address.front() & 1U) != 0) {
        return 0;
    }
    if ((address.front() & 2U) == 0) {
        return value;
    }
    if (!local) {
        local = value;
    }
    return 0;
}

/**
 * @brief Find a usable local Ethernet node on platforms exposing interface metadata.
 * @return Node or zero to request a random multicast fallback.
 */
std::uint64_t HardwareNode() {
#ifdef _WIN32
    const auto library = LoadLibraryExW(L"iphlpapi.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (library == nullptr) {
        return 0;
    }
    const ScopeExit close([library]() noexcept { FreeLibrary(library); });
    using Enumerate = ULONG(WINAPI*)(ULONG, ULONG, void*, IP_ADAPTER_ADDRESSES*, ULONG*);
    const auto enumerate =
        std::bit_cast<Enumerate>(GetProcAddress(library, "GetAdaptersAddresses"));
    if (!enumerate) {
        return 0;
    }
    ULONG required = 16 * 1024;
    for (unsigned attempt = 0; attempt < 3; ++attempt) {
        std::vector<std::max_align_t> buffer(
            (required + sizeof(std::max_align_t) - 1) / sizeof(std::max_align_t));
        auto*      adapter = reinterpret_cast<IP_ADAPTER_ADDRESSES*>(buffer.data());
        const auto status  = enumerate(
            AF_UNSPEC,
            GAA_FLAG_SKIP_UNICAST | GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST |
                GAA_FLAG_SKIP_DNS_SERVER,
            nullptr,
            adapter,
            &required);
        if (status == ERROR_BUFFER_OVERFLOW && required < 8 * 1024 * 1024) {
            continue;
        }
        if (status != ERROR_SUCCESS) {
            return 0;
        }
        std::uint64_t local = 0;
        for (auto* entry = adapter; entry; entry = entry->Next) {
            if (entry->IfType != IF_TYPE_SOFTWARE_LOOPBACK && entry->PhysicalAddressLength == 6) {
                const auto found =
                    Consider(std::span<const std::uint8_t, 6>(entry->PhysicalAddress, 6), local);
                if (found) {
                    return found;
                }
            }
        }
        return local;
    }
    return 0;
#elif defined(COMMON_HAS_UUID_INTERFACES)
    ifaddrs* interfaces = nullptr;
    if (getifaddrs(&interfaces) != 0) {
        return 0;
    }
    const ScopeExit release([interfaces]() noexcept { freeifaddrs(interfaces); });
    std::uint64_t   local = 0;
    for (auto* entry = interfaces; entry; entry = entry->ifa_next) {
        if (!entry->ifa_addr || (entry->ifa_flags & IFF_LOOPBACK)) {
            continue;
        }
#ifdef __linux__
        if (entry->ifa_addr->sa_family != AF_PACKET) {
            continue;
        }
        const auto* link = reinterpret_cast<const sockaddr_ll*>(entry->ifa_addr);
        if (link->sll_halen != 6) {
            continue;
        }
        const auto* bytes = link->sll_addr;
#else
        if (entry->ifa_addr->sa_family != AF_LINK) {
            continue;
        }
        const auto* link = reinterpret_cast<const sockaddr_dl*>(entry->ifa_addr);
        if (link->sdl_alen != 6) {
            continue;
        }
        const auto* bytes = reinterpret_cast<const std::uint8_t*>(LLADDR(link));
#endif
        const auto node = Consider(std::span<const std::uint8_t, 6>(bytes, 6), local);
        if (node) {
            return node;
        }
    }
    return local;
#else
    return 0;
#endif
}

}  // namespace

/**
 * @brief Prefer a hardware address, retaining one random local node if necessary.
 * @return Stable process node or the fallback entropy failure.
 */
Result<std::uint64_t, std::error_code> GetUuidNode() {
    using Return = Result<std::uint64_t, std::error_code>;
    static std::atomic<std::uint64_t> cached{0};
    auto                              prior = cached.load(std::memory_order_acquire);
    if (prior) {
        return Return::Success(prior);
    }
    const ScopedBlockingCall blocking(BlockingType::MAY_BLOCK);
    auto                     candidate = HardwareNode();
    if (!candidate) {
        std::array<std::uint8_t, 6> bytes;
        if (const auto error = FillRandomBytes(std::as_writable_bytes(std::span(bytes)))) {
            return Return::Failure(error);
        }
        bytes.front() |= 1U;
        candidate = Detail::ReadUuidField(bytes);
    }
    return Return::Success(
        cached.compare_exchange_strong(prior, candidate, std::memory_order_acq_rel) ? candidate
                                                                                    : prior);
}

}  // namespace XOS::Common
