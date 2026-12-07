/**
 * @file linux-tun-smoke.cc
 * @brief Exercises the Linux TUN path inside a private network namespace.
 */

#include <net-proxy/net-proxy.h>

#include <common/functional/scope-exit.h>

#include <algorithm>
#include <array>
#include <cerrno>
#include <chrono>
#include <cstdlib>
#include <iostream>
#include <string_view>

#include <arpa/inet.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <sched.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

namespace {

using XOS::Common::Deadline;
using XOS::NetProxy::VirtualNetwork;

/**
 * @brief Check a kernel operation or packet invariant.
 * @param condition Expected condition.
 * @param description Diagnostic printed if the condition fails.
 */
void Require(bool condition, std::string_view description) {
    if (!condition) {
        std::cerr << description << '\n';
        std::exit(1);
    }
}

/**
 * @brief Check that a kernel interface owns the expected IPv4 or IPv6 address.
 * @param name Interface name borrowed during enumeration.
 * @param family Address family to inspect.
 * @param address Numeric expected address as formatted by inet_ntop.
 * @return True if the interface reports the address.
 */
bool HasAddress(std::string_view name, int family, std::string_view address) {
    ifaddrs* addresses = nullptr;
    Require(getifaddrs(&addresses) == 0, "getifaddrs failed");
    const XOS::Common::ScopeExit release([addresses]() noexcept { freeifaddrs(addresses); });
    for (const auto* entry = addresses; entry != nullptr; entry = entry->ifa_next) {
        if (entry->ifa_addr == nullptr || entry->ifa_addr->sa_family != family ||
            name != entry->ifa_name) {
            continue;
        }
        const auto* bytes =
            family == AF_INET
                ? static_cast<const void*>(
                      &reinterpret_cast<const sockaddr_in*>(entry->ifa_addr)->sin_addr)
                : static_cast<const void*>(
                      &reinterpret_cast<const sockaddr_in6*>(entry->ifa_addr)->sin6_addr);
        std::array<char, INET6_ADDRSTRLEN> text{};
        if (inet_ntop(family, bytes, text.data(), text.size()) != nullptr &&
            text.data() == address) {
            return true;
        }
    }
    return false;
}

/**
 * @brief Verify that a connected subnet routes UDP through TUN in both directions.
 * @param network Open IPv4 TUN configured for the documentation subnet 192.0.2.0/24.
 */
void VerifyUdp(VirtualNetwork& network) {
    const int socketFd = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0);
    Require(socketFd >= 0, "UDP socket creation failed");
    const XOS::Common::ScopeExit closeSocket(
        [socketFd]() noexcept { static_cast<void>(close(socketFd)); });
    const timeval timeout{2, 0};
    Require(
        setsockopt(socketFd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout)) == 0,
        "could not set socket deadline");

    sockaddr_in local{};
    local.sin_family = AF_INET;
    Require(inet_pton(AF_INET, "192.0.2.1", &local.sin_addr) == 1, "invalid local fixture address");
    Require(
        bind(socketFd, reinterpret_cast<const sockaddr*>(&local), sizeof(local)) == 0,
        "could not bind to TUN address");
    sockaddr_in peer{};
    peer.sin_family = AF_INET;
    peer.sin_port   = htons(5051);
    Require(inet_pton(AF_INET, "192.0.2.2", &peer.sin_addr) == 1, "invalid peer fixture address");
    const std::array<char, 4> payload{'p', 'i', 'n', 'g'};
    Require(
        sendto(
            socketFd,
            payload.data(),
            payload.size(),
            0,
            reinterpret_cast<const sockaddr*>(&peer),
            sizeof(peer)) == 4,
        "connected subnet did not route the UDP fixture");

    // Skip IPv6 control packets generated when the device came up.
    std::array<std::byte, 65575> buffer{};
    const auto                   deadline   = Deadline::After(std::chrono::seconds(2));
    std::size_t                  packetSize = 0;
    while (!deadline.IsExpired()) {
        const auto read = network.ReadPacket(buffer, deadline);
        if (!read) {
            std::cerr << read.GetError().message() << '\n';
            break;
        }
        if (read.GetValue() == 32 && buffer[0] == std::byte{0x45} && buffer[9] == std::byte{17}) {
            packetSize = read.GetValue();
            break;
        }
    }
    Require(packetSize == 32, "IPv4 UDP packet did not reach the virtual interface");

    // Reflect the packet. Swapping the IPv4 endpoints preserves the IP header checksum.
    std::swap_ranges(buffer.begin() + 12, buffer.begin() + 16, buffer.begin() + 16);
    std::swap_ranges(buffer.begin() + 20, buffer.begin() + 22, buffer.begin() + 22);
    buffer[26]         = {};
    buffer[27]         = {};
    const auto written = network.WritePacket(
        std::span(buffer).first(packetSize), Deadline::After(std::chrono::seconds(2)));
    if (!written) {
        std::cerr << written.GetError().message() << '\n';
    }
    Require(static_cast<bool>(written), "reply could not be injected into the virtual interface");

    std::array<char, 4> received{};
    Require(
        recv(socketFd, received.data(), received.size(), 0) == 4 && received == payload,
        "reflected UDP packet did not reach the socket");
    const auto stats = network.GetTrafficStats();
    Require(
        stats.packets_from_system_ >= 1 && stats.bytes_from_system_ >= packetSize &&
            stats.packets_to_system_ == 1 && stats.bytes_to_system_ == packetSize,
        "native traffic statistics do not match the packet transfers");
}

}  // namespace

/**
 * @brief Run the native smoke test with an isolated routing table.
 * @return Zero on success, 77 when no private namespace can be created, or one on failure.
 */
int main() {
    if (unshare(CLONE_NEWNET) == -1) {
        std::cerr << "private network namespace: "
                  << std::error_code(errno, std::generic_category()).message() << '\n';
        return 77;
    }
    {
        auto opened = VirtualNetwork::Open(
            {.name_ = "xos-test4", .address_ = "192.0.2.1/24", .driver_path_ = {}});
        if (!opened) {
            std::cerr << "open IPv4 TUN: " << opened.GetError().message() << '\n';
            return 1;
        }
        Require(HasAddress("xos-test4", AF_INET, "192.0.2.1"), "IPv4 address is absent");
        VerifyUdp(opened.GetValue());
    }
    Require(if_nametoindex("xos-test4") == 0, "IPv4 TUN remained registered after closing");
    {
        const auto opened = VirtualNetwork::Open({
            .name_        = "xos-test6",
            .mtu_         = 1280,
            .address_     = "2001:db8:44::1/64",
            .driver_path_ = {},
        });
        if (!opened) {
            std::cerr << "open IPv6 TUN: " << opened.GetError().message() << '\n';
            return 1;
        }
        Require(HasAddress("xos-test6", AF_INET6, "2001:db8:44::1"), "IPv6 address is absent");
    }
    Require(if_nametoindex("xos-test6") == 0, "IPv6 TUN remained registered after closing");
    std::cout << "native Linux TUN smoke test passed\n";
    return 0;
}
