/**
 * @file linux-tun-bench.cc
 * @brief Measures checked UDP reflection through a real TUN in an isolated network namespace.
 */

#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif

#include <net-proxy/net-proxy.h>

#include <common/functional/scope-exit.h>

#include <algorithm>
#include <array>
#include <cerrno>
#include <chrono>
#include <cstdlib>
#include <iomanip>
#include <iostream>
#include <string_view>

#include <arpa/inet.h>
#include <fcntl.h>
#include <sched.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

namespace {

using namespace XOS::NetProxy;
using XOS::Common::Deadline;

/**
 * @brief Packets in one burst, below the TUN and UDP socket queue capacities.
 */
constexpr std::size_t kBurstSize = 32;

/**
 * @brief Number of bursts per timed run and fixed IPv4 and UDP header size.
 */
constexpr std::size_t kIterations = 750;
constexpr std::size_t kHeaders    = 28;

/**
 * @brief Storage for one test IP packet or one UDP payload, up to 1400 bytes.
 */
using TestBuffer = std::array<std::byte, 1400>;

/**
 * @brief Abort when an operation or delivery invariant fails.
 * @param success Expected result.
 * @param description Diagnostic written on failure.
 */
void Require(bool success, std::string_view description) {
    if (!success) {
        std::cerr << description << '\n';
        std::exit(1);
    }
}

/**
 * @brief Prevent autonomous IPv6 control packets in the benchmark's private routing table.
 */
void ConfigureNamespace() {
    const int setting = open("/proc/sys/net/ipv6/conf/default/disable_ipv6", O_WRONLY | O_CLOEXEC);
    if (setting == -1 && errno == ENOENT) {
        return;
    }
    Require(setting >= 0, "could not isolate IPv6 control traffic");
    const XOS::Common::ScopeExit closeSetting([setting]() noexcept { close(setting); });
    Require(write(setting, "1", 1) == 1, "could not disable IPv6 on newly created interfaces");
}

/**
 * @brief Create a UDP socket whose peer is reachable only through the benchmark TUN.
 * @return Owned socket descriptor, bound to the local address.
 */
int OpenSocket() {
    const int descriptor = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0);
    Require(descriptor >= 0, "could not open UDP socket");
    const timeval timeout{2, 0};
    Require(
        setsockopt(descriptor, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout)) == 0,
        "could not set UDP receive timeout");
    sockaddr_in local{};
    local.sin_family      = AF_INET;
    local.sin_addr.s_addr = htonl(0xc0000201);
    sockaddr_in peer{};
    peer.sin_family      = AF_INET;
    peer.sin_port        = htons(5051);
    peer.sin_addr.s_addr = htonl(0xc0000202);
    Require(
        bind(descriptor, reinterpret_cast<const sockaddr*>(&local), sizeof(local)) == 0 &&
            connect(descriptor, reinterpret_cast<const sockaddr*>(&peer), sizeof(peer)) == 0,
        "could not establish the TUN test route");
    return descriptor;
}

/**
 * @brief Reverse one fixture packet in place without changing any UDP payload bytes.
 * @param packet Complete IPv4 UDP packet already checked by the common wrapper.
 */
void Reflect(std::span<std::byte> packet) {
    Require(
        packet.size() >= kHeaders && packet[0] == std::byte{0x45} && packet[9] == std::byte{17},
        "unexpected packet in the private TUN");
    std::swap_ranges(packet.begin() + 12, packet.begin() + 16, packet.begin() + 16);
    std::swap_ranges(packet.begin() + 20, packet.begin() + 22, packet.begin() + 22);
    packet[26] = {};
    packet[27] = {};
}

/**
 * @brief Check short bursts, truncation, timeout and exact receive counters on the TUN.
 * @param network TUN configured with the benchmark route.
 * @param socket Connected UDP fixture socket.
 */
void VerifyReceiveEdges(VirtualNetwork& network, int socket) {
    constexpr std::size_t                    length = 64;
    std::array<std::byte, length - kHeaders> payload{};
    Require(
        send(socket, payload.data(), payload.size(), 0) == static_cast<ssize_t>(payload.size()),
        "could not send the packet for the short slot");
    payload[0] = std::byte{42};
    Require(
        send(socket, payload.data(), payload.size(), 0) == static_cast<ssize_t>(payload.size()),
        "could not send the packet for the full slot");

    std::array<std::array<std::byte, length>, 8> buffers;
    std::array<PacketReadSlot, buffers.size()>   slots;
    for (std::size_t index = 0; index < slots.size(); ++index) {
        slots[index].buffer_ = buffers[index];
    }
    slots.front().buffer_ = slots.front().buffer_.first(length - 1);
    constexpr Deadline noWait(Deadline::TimePoint::min());
    const auto         read = network.ReadPackets(slots, noWait);
    Require(
        read && read.GetValue() == 2 && slots[0].error_ == std::errc::message_size &&
            slots[0].GetPacket().empty() && slots[1].GetPacket().size() == length &&
            slots[1].GetPacket()[kHeaders] == std::byte{42},
        "short native batch lost its truncation error or next packet");
    const auto stats = network.GetTrafficStats();
    Require(
        stats.packets_from_system_ == 1 && stats.bytes_from_system_ == length,
        "short native batch counted a truncated packet");
    const auto empty = network.ReadPackets(slots, Deadline::After(std::chrono::milliseconds(3)));
    Require(
        !empty && empty.GetError() == std::errc::timed_out, "empty native TUN did not time out");
}

/**
 * @brief Time a TUN round trip with identical payloads, ordering checks and counter checks.
 * @param length Complete IP packet size in bytes.
 * @param batch Use the public batch entry points when true.
 * @param native Allow the library to select native batching when true.
 * @return Delivered UDP round trips per second.
 */
double Measure(std::size_t length, bool batch, bool native) {
    auto opened = VirtualNetwork::Open({
        .address_                = "192.0.2.1/24",
        .enable_native_batching_ = native,
    });
    if (!opened) {
        std::cerr << "TUN setup: " << opened.GetError().message() << '\n';
        std::exit(1);
    }
    auto&                        network = opened.GetValue();
    const int                    socket  = OpenSocket();
    const XOS::Common::ScopeExit closeSocket([socket]() noexcept { close(socket); });
    const auto                   payloadLength = length - kHeaders;
    if (batch) {
        VerifyReceiveEdges(network, socket);
    }
    const auto initial = network.GetTrafficStats();

    // Keep socket message metadata and all packet storage outside the measured loop.
    std::array<TestBuffer, kBurstSize>     outbound{};
    std::array<TestBuffer, kBurstSize>     tunneled;
    std::array<PacketReadSlot, kBurstSize> slots;
    std::array<PacketView, kBurstSize>     replies;
    std::array<iovec, kBurstSize>          payloads;
    std::array<mmsghdr, kBurstSize>        messages{};
    for (std::size_t index = 0; index < kBurstSize; ++index) {
        outbound[index][0]                 = static_cast<std::byte>(index);
        slots[index].buffer_               = std::span(tunneled[index]).first(length);
        replies[index]                     = PacketView(tunneled[index]).first(length);
        payloads[index]                    = {outbound[index].data(), payloadLength};
        messages[index].msg_hdr.msg_iov    = &payloads[index];
        messages[index].msg_hdr.msg_iovlen = 1;
    }

    constexpr Deadline noWait(Deadline::TimePoint::min());
    TestBuffer         received;
    const auto         before = Deadline::Clock::now();
    for (std::size_t iteration = 0; iteration < kIterations; ++iteration) {
        const auto marker = static_cast<std::byte>(iteration & 0xff);
        for (auto& payload : outbound) {
            payload[1] = marker;
        }
        Require(sendmmsg(socket, messages.data(), kBurstSize, 0) == kBurstSize, "UDP burst failed");
        if (batch) {
            const auto count = network.ReadPackets(slots, noWait);
            Require(count && count.GetValue() == kBurstSize, "short TUN batch read");
            for (auto& slot : slots) {
                Require(slot.GetPacket().size() == length, "invalid TUN packet in batch");
                Reflect(slot.buffer_.first(length));
            }
            const auto sent = network.WritePackets(replies, noWait);
            Require(sent.packets_written_ == kBurstSize && !sent.error_, "short TUN batch write");
        } else {
            for (auto& slot : slots) {
                const auto count = network.ReadPacket(slot.buffer_, noWait);
                Require(count && count.GetValue() == length, "invalid scalar TUN read");
                Reflect(slot.buffer_.first(length));
            }
            for (const auto packet : replies) {
                Require(static_cast<bool>(network.WritePacket(packet, noWait)), "TUN write failed");
            }
        }
        for (const auto& payload : outbound) {
            Require(
                recv(socket, received.data(), received.size(), 0) ==
                        static_cast<ssize_t>(payloadLength) &&
                    std::ranges::equal(
                        std::span(received).first(payloadLength),
                        std::span(payload).first(payloadLength)),
                "UDP reply was dropped, duplicated, reordered or corrupted");
        }
    }
    const auto elapsed = std::chrono::duration<double>(Deadline::Clock::now() - before);

    constexpr auto expected = kBurstSize * kIterations;
    const auto     stats    = network.GetTrafficStats();
    Require(
        stats.packets_from_system_ - initial.packets_from_system_ == expected &&
            stats.bytes_from_system_ - initial.bytes_from_system_ == expected * length &&
            stats.packets_to_system_ == expected && stats.bytes_to_system_ == expected * length,
        "TUN traffic statistics do not match successful transfers");
    return expected / elapsed.count();
}

/**
 * @brief Print warmed-up median round-trip rates from alternating scalar and batch runs.
 * @param length Complete test IP packet size in bytes.
 */
void Compare(std::size_t length) {
    static_cast<void>(Measure(length, true, true));
    std::array<double, 5> single;
    std::array<double, 5> portable;
    std::array<double, 5> native;
    for (std::size_t index = 0; index < single.size(); ++index) {
        if (index % 2 == 0) {
            single[index]   = Measure(length, false, false);
            portable[index] = Measure(length, true, false);
            native[index]   = Measure(length, true, true);
        } else {
            native[index]   = Measure(length, true, true);
            portable[index] = Measure(length, true, false);
            single[index]   = Measure(length, false, false);
        }
    }
    std::ranges::sort(single);
    std::ranges::sort(portable);
    std::ranges::sort(native);
    std::cout << length << " bytes, single " << single[single.size() / 2] << " pps, portable batch "
              << portable[portable.size() / 2] << " pps, native requested "
              << native[native.size() / 2] << " pps\n";
}

}  // namespace

/**
 * @brief Run real TUN timing in a private network namespace with no external connections.
 * @return Zero on success, 77 if isolation is unavailable, or one if delivery fails.
 */
int main() {
    if (unshare(CLONE_NEWNET) == -1) {
        std::cerr << "private network namespace: "
                  << std::error_code(errno, std::generic_category()).message() << '\n';
        return 77;
    }
    ConfigureNamespace();
    std::cout << std::fixed << std::setprecision(0);
    Compare(64);
    Compare(1400);
}
