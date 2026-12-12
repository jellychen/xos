/**
 * @file udp-probe.cc
 * @brief Verifies real packet I/O with a reflected UDP probe on a single test route.
 */

#include "udp-probe.h"

#include <common/functional/scope-exit.h>

#include <algorithm>
#include <array>
#include <cerrno>
#include <chrono>
#include <thread>

#if defined(_WIN32)
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>
#endif

namespace XOS::NetProxy::Benchmark {
namespace {

/**
 * @brief Minimum IPv4 header plus one UDP header in bytes.
 */
constexpr std::size_t kHeaders = 28;

/**
 * @brief Known probe payload used by the native and Apple host tests.
 */
constexpr std::array<char, 8> kPayload{'x', 'o', 's', '-', 'p', 'i', 'n', 'g'};

/**
 * @brief Peer and local network-order bytes of the documentation addresses.
 */
constexpr std::array<std::byte, 4> kLocalBytes{
    std::byte{198},
    std::byte{51},
    std::byte{100},
    std::byte{29}};
constexpr std::array<std::byte, 4> kPeerBytes{
    std::byte{198},
    std::byte{51},
    std::byte{100},
    std::byte{30}};

#if defined(_WIN32)
/**
 * @brief Native Windows socket identifier and failure sentinel.
 */
using Socket                    = SOCKET;
constexpr Socket kInvalidSocket = INVALID_SOCKET;
#else
/**
 * @brief Native POSIX socket descriptor and failure sentinel.
 */
using Socket                    = int;
constexpr Socket kInvalidSocket = -1;
#endif

/**
 * @brief Report the most recent native socket error.
 * @return Winsock error or POSIX errno.
 */
std::error_code SocketError() noexcept {
#if defined(_WIN32)
    return {WSAGetLastError(), std::system_category()};
#else
    return {errno, std::generic_category()};
#endif
}

/**
 * @brief End ownership of a socket.
 * @param socketFd Open socket owned by the caller.
 */
void CloseSocket(Socket socketFd) noexcept {
#if defined(_WIN32)
    static_cast<void>(closesocket(socketFd));
#else
    static_cast<void>(close(socketFd));
#endif
}

/**
 * @brief Check the complete route, port, and payload of the test packet.
 * @param packet IP packet from the virtual device.
 * @return True only for the expected outbound UDP probe.
 */
bool IsProbe(std::span<const std::byte> packet) noexcept {
    return packet.size() == kHeaders + kPayload.size() && packet[0] == std::byte{0x45} &&
           packet[9] == std::byte{17} &&
           std::equal(kLocalBytes.begin(), kLocalBytes.end(), packet.begin() + 12) &&
           std::equal(kPeerBytes.begin(), kPeerBytes.end(), packet.begin() + 16) &&
           packet[22] == static_cast<std::byte>(kPeerPort >> 8) &&
           packet[23] == static_cast<std::byte>(kPeerPort & 255) &&
           std::equal(
               packet.begin() + kHeaders, packet.end(), std::as_bytes(std::span(kPayload)).begin());
}

}  // namespace

/**
 * @brief Locate and return a probe packet through the interface.
 * @param network Tunnel controlled by the test host.
 * @param deadline Latest time to receive and return the packet.
 * @return Success or the first I/O or statistics failure.
 */
Result<void> ReflectUdpProbe(AsyncVirtualNetwork& network, Common::Deadline deadline) noexcept {
    const auto                    before = network.GetTrafficStats();
    std::array<std::byte, 65575>  buffer{};
    std::array<PacketReadSlot, 1> slots{{{.buffer_ = buffer}}};
    // A new tunnel can also deliver unrelated control traffic. Reflect only our exact payload.
    while (!deadline.IsExpired()) {
        if (const auto submitted = network.SubmitRead(slots, deadline); !submitted) {
            return submitted;
        }
        const auto completion = network.Dispatch(deadline);
        if (!completion.read_ || !*completion.read_) {
            return Result<void>::Failure(
                completion.read_ ? completion.read_->GetError()
                                 : std::make_error_code(std::errc::timed_out));
        }
        if (completion.read_->GetValue() != 1 || slots[0].error_) {
            return Result<void>::Failure(
                slots[0].error_ ? slots[0].error_
                                : std::make_error_code(std::errc::protocol_error));
        }
        const auto packet = slots[0].buffer_.first(slots[0].size_);
        if (!IsProbe(packet)) {
            continue;
        }

        // Swapping IPv4 endpoints preserves the IP header checksum. IPv4 permits UDP checksum zero.
        std::swap_ranges(packet.begin() + 12, packet.begin() + 16, packet.begin() + 16);
        std::swap_ranges(packet.begin() + 20, packet.begin() + 22, packet.begin() + 22);
        packet[26] = {};
        packet[27] = {};
        const std::array<PacketView, 1> replies{packet};
        if (const auto submitted = network.SubmitWrite(replies, deadline); !submitted) {
            return submitted;
        }
        const auto written = network.Dispatch(deadline);
        if (!written.write_ || written.write_->error_ || written.write_->packets_written_ != 1) {
            return Result<void>::Failure(
                written.write_ && written.write_->error_
                    ? written.write_->error_
                    : std::make_error_code(std::errc::timed_out));
        }
        const auto after = network.GetTrafficStats();
        if (after.packets_from_system_ <= before.packets_from_system_ ||
            after.bytes_from_system_ - before.bytes_from_system_ < packet.size() ||
            after.packets_to_system_ != before.packets_to_system_ + 1 ||
            after.bytes_to_system_ != before.bytes_to_system_ + packet.size()) {
            return Result<void>::Failure(std::make_error_code(std::errc::protocol_error));
        }
        return Result<void>::Success();
    }
    return Result<void>::Failure(std::make_error_code(std::errc::timed_out));
}

/**
 * @brief Run both sides of the test UDP exchange and compare the received payload.
 * @param network Tunnel address and route configured by the platform.
 * @param deadline Latest time for address activation and packet reflection.
 * @return Success, a socket or device error, or a payload mismatch.
 */
Result<void> RunUdpProbe(AsyncVirtualNetwork& network, Common::Deadline deadline) noexcept {
#if defined(_WIN32)
    WSADATA winsock{};
    if (const int status = WSAStartup(MAKEWORD(2, 2), &winsock); status != 0) {
        return Result<void>::Failure(std::error_code(status, std::system_category()));
    }
    const Common::ScopeExit cleanup([]() noexcept { static_cast<void>(WSACleanup()); });
#endif
    const Socket socketFd = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (socketFd == kInvalidSocket) {
        return Result<void>::Failure(SocketError());
    }
    const Common::ScopeExit closeSocket([socketFd]() noexcept { CloseSocket(socketFd); });
#if defined(_WIN32)
    const DWORD timeout = 2000;
#else
    const timeval timeout{2, 0};
#endif
    if (setsockopt(
            socketFd,
            SOL_SOCKET,
            SO_RCVTIMEO,
            reinterpret_cast<const char*>(&timeout),
            sizeof(timeout)) != 0) {
        return Result<void>::Failure(SocketError());
    }

    sockaddr_in local{};
    local.sin_family = AF_INET;
    sockaddr_in peer{};
    peer.sin_family = AF_INET;
    peer.sin_port   = htons(kPeerPort);
#if defined(_WIN32)
    if (InetPtonA(AF_INET, kLocalAddress, &local.sin_addr) != 1 ||
        InetPtonA(AF_INET, kPeerAddress, &peer.sin_addr) != 1) {
#else
    if (inet_pton(AF_INET, kLocalAddress, &local.sin_addr) != 1 ||
        inet_pton(AF_INET, kPeerAddress, &peer.sin_addr) != 1) {
#endif
        return Result<void>::Failure(std::make_error_code(std::errc::invalid_argument));
    }

    // Windows may report the address as tentative immediately after adapter creation.
    while (bind(socketFd, reinterpret_cast<const sockaddr*>(&local), sizeof(local)) != 0) {
        const auto error = SocketError();
#if defined(_WIN32)
        const bool waitingForAddress = error.value() == WSAEADDRNOTAVAIL;
#else
        const bool waitingForAddress = error == std::errc::address_not_available;
#endif
        if (!waitingForAddress || deadline.IsExpired()) {
            return Result<void>::Failure(error);
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    if (sendto(
            socketFd,
            kPayload.data(),
            kPayload.size(),
            0,
            reinterpret_cast<const sockaddr*>(&peer),
            sizeof(peer)) != kPayload.size()) {
        return Result<void>::Failure(SocketError());
    }
    const auto reflected = ReflectUdpProbe(network, deadline);
    if (!reflected) {
        return reflected;
    }
    std::array<char, kPayload.size()> received{};
    const auto                        size = recv(socketFd, received.data(), received.size(), 0);
    if (size < 0) {
        return Result<void>::Failure(SocketError());
    }
    return static_cast<std::size_t>(size) == received.size() && received == kPayload
               ? Result<void>::Success()
               : Result<void>::Failure(std::make_error_code(std::errc::protocol_error));
}

}  // namespace XOS::NetProxy::Benchmark
