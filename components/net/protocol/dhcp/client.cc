/**
 * @file client.cc
 * @brief Encodes DHCPv4 requests and validates offers and acknowledgments.
 */

#include "client.h"
#include "core/completion.h"
#include "core/curl-support.h"
#include "core/datagram.h"
#include "core/error.h"
#include "core/io-task.h"
#include "core/io-wait.h"

#include <algorithm>
#include <random>

namespace Net {
namespace {

using Clock = std::chrono::steady_clock;
using namespace std::chrono_literals;

/**
 * @brief DHCP cookie separating BOOTP's fixed header from options.
 */
constexpr std::string_view kCookie("\x63\x82\x53\x63", 4);

/**
 * @brief Internal reply fields needed by both discovery and lease confirmation.
 */
struct Offer {
    /**
     * @brief DHCP message type.
     */
    std::uint8_t type_ = 0;

    /**
     * @brief IPv4 address and server bytes retained for a follow-up DHCPREQUEST.
     */
    std::string address_, server_;

    /**
     * @brief Public server parameters.
     */
    DhcpLease lease_;
};

/**
 * @brief Format one IPv4 address from four bytes.
 * @param bytes Network-order IPv4 address.
 * @return Dotted decimal address.
 */
std::string Address(std::string_view bytes) {
    std::string address;
    for (const auto byte : bytes) {
        if (!address.empty()) {
            address.push_back('.');
        }
        address.append(std::to_string(static_cast<std::uint8_t>(byte)));
    }
    return address;
}

/**
 * @brief Append a DHCPv4 option with a one-byte length.
 * @param packet Outgoing DHCP message.
 * @param code DHCP option code.
 * @param bytes Option payload.
 */
void Append(std::string& packet, char code, std::string_view bytes) {
    packet.push_back(code);
    packet.push_back(static_cast<char>(bytes.size()));
    packet.append(bytes);
}

/**
 * @brief Create a DISCOVER or REQUEST message with an explicit transaction and hardware identity.
 * @param transaction Four-byte transaction identifier.
 * @param hardware Client Ethernet address as six raw bytes.
 * @param offer Selected offer for DHCPREQUEST, or null when discovering.
 * @return Complete DHCP datagram.
 */
std::string Packet(std::string_view transaction, std::string_view hardware, const Offer* offer) {
    std::string packet(236, '\0');
    packet[0]  = 1;
    packet[1]  = 1;
    packet[2]  = 6;
    packet[10] = static_cast<char>(0x80);
    packet.replace(4, 4, transaction);
    packet.replace(28, 6, hardware);
    packet.append(kCookie);
    Append(packet, 53, offer ? std::string_view("\x03", 1) : std::string_view("\x01", 1));
    Append(packet, 55, std::string_view("\x01\x03\x06\x33\x36", 5));
    if (offer) {
        Append(packet, 50, offer->address_);
        Append(packet, 54, offer->server_);
    }
    packet.push_back(static_cast<char>(0xff));
    packet.resize(std::max<std::size_t>(packet.size(), 300));
    return packet;
}

/**
 * @brief Decode matching Ethernet DHCPv4 response options.
 * @param bytes Complete reply.
 * @param transaction Four-byte identifier sent by the client.
 * @param hardware Ethernet address used in the request.
 * @return Decoded reply or an empty result for a malformed or unrelated packet.
 */
std::optional<Offer>
Parse(std::string_view bytes, std::string_view transaction, std::string_view hardware) {
    if (bytes.size() < 241 || bytes.substr(0, 3) != std::string_view("\x02\x01\x06", 3) ||
        bytes.substr(4, 4) != transaction || bytes.substr(28, 6) != hardware ||
        bytes.substr(236, 4) != kCookie) {
        return std::nullopt;
    }
    Offer offer;
    offer.address_        = bytes.substr(16, 4);
    offer.lease_.address_ = Address(offer.address_);
    bytes.remove_prefix(240);
    while (!bytes.empty()) {
        const auto code = static_cast<std::uint8_t>(bytes.front());
        bytes.remove_prefix(1);
        if (code == 255) {
            return offer;
        }
        if (code == 0) {
            continue;
        }
        if (bytes.empty()) {
            return std::nullopt;
        }
        const auto size = static_cast<std::uint8_t>(bytes.front());
        bytes.remove_prefix(1);
        if (size > bytes.size()) {
            return std::nullopt;
        }
        const auto value = bytes.substr(0, size);
        bytes.remove_prefix(size);
        if (code == 53 && size == 1) {
            offer.type_ = static_cast<std::uint8_t>(value[0]);
        } else if (code == 54 && size == 4) {
            offer.server_        = value;
            offer.lease_.server_ = Address(value);
        } else if (code == 1 && size == 4) {
            offer.lease_.subnet_mask_ = Address(value);
        } else if (code == 51 && size == 4) {
            offer.lease_.lifetime_seconds_ = 0;
            for (const auto byte : value) {
                offer.lease_.lifetime_seconds_ =
                    (offer.lease_.lifetime_seconds_ << 8) | static_cast<std::uint8_t>(byte);
            }
        } else if ((code == 3 || code == 6) && size % 4 == 0) {
            auto& list = code == 3 ? offer.lease_.routers_ : offer.lease_.dns_servers_;
            for (std::size_t offset = 0; offset < size; offset += 4) {
                list.push_back(Address(value.substr(offset, 4)));
            }
        }
    }
    return std::nullopt;
}

/**
 * @brief Exchange a DHCP offer and optionally request the selected lease.
 * @param hardware Caller-provided Ethernet MAC address.
 * @param acquire Whether to confirm the offered lease.
 * @param server Numeric unicast or broadcast address.
 * @param serverPort Destination UDP port.
 * @param clientPort Local UDP port, or zero for a temporary socket.
 * @return Operation completing with the offered or acknowledged lease.
 */
Detail::IoTask<DhcpLease> RequestLease(
    DhcpClient::HardwareAddress hardware,
    bool                        acquire,
    std::string                 server,
    std::uint16_t               serverPort,
    std::uint16_t               clientPort) {
    if ((hardware[0] & 1) != 0 ||
        std::all_of(hardware.begin(), hardware.end(), [](auto byte) { return byte == 0; })) {
        throw std::invalid_argument("DHCP requires a valid unicast hardware address");
    }
    std::random_device entropy;
    const auto         id = static_cast<std::uint32_t>(entropy());
    const char         transaction[]{
        static_cast<char>(id >> 24),
        static_cast<char>(id >> 16),
        static_cast<char>(id >> 8),
        static_cast<char>(id)};
    const std::string_view xid(transaction, sizeof(transaction));
    const std::string_view mac(reinterpret_cast<const char*>(hardware.data()), hardware.size());
    Detail::Datagram       socket(server, serverPort, clientPort, true);
    std::optional<Offer>   selected;
    auto                   retryDelay = 4s;
    std::uniform_int_distribution<int> jitter(-1000, 1000);
    for (;;) {
        const auto outgoing = Packet(xid, mac, selected ? &*selected : nullptr);
        while (!socket.TrySend(outgoing)) {
            co_await Detail::AwaitSocket(socket.Handle(), CURL_WAIT_POLLOUT);
        }

        // Keep the same transaction identifier across retries. The reactor enforces the
        // caller's total deadline even when the randomized retry would occur later.
        const auto retryAt = Clock::now() + retryDelay + std::chrono::milliseconds(jitter(entropy));
        retryDelay         = std::min(retryDelay * 2, 64s);
        while (Clock::now() < retryAt) {
            const auto incoming = socket.TryReceive();
            if (incoming) {
                auto response = Parse(*incoming, xid, mac);
                if (response && !response->server_.empty() &&
                    (!selected || response->server_ == selected->server_)) {
                    if (selected && response->type_ == 6) {
                        throw Error(ErrorKind::TRANSPORT, "DHCP server denied the requested lease");
                    }
                    if (response->type_ == (selected ? 5 : 2) &&
                        response->lease_.address_ != "0.0.0.0" &&
                        (!selected || response->address_ == selected->address_)) {
                        if (!acquire || selected) {
                            co_return std::move(response->lease_);
                        }
                        selected   = std::move(response);
                        retryDelay = 4s;
                        break;
                    }
                }
            }
            auto readable  = Detail::AwaitSocket(socket.Handle(), CURL_WAIT_POLLIN);
            readable.wake_ = retryAt;
            co_await readable;
        }
    }
}

}  // namespace

/**
 * @brief Discover an offer and optionally request its lease.
 * @param hardware Ethernet MAC address of the requesting interface.
 * @param acquire Whether to request the lease after discovering it.
 * @param server Numeric IPv4 destination, which may be broadcast.
 * @param serverPort Server DHCP port.
 * @param clientPort Local DHCP port, or zero for a temporary socket.
 * @param timeout Positive transaction deadline in milliseconds.
 * @param stop Optional cancellation token.
 * @return The offered or acknowledged lease parameters.
 */
DhcpLease DhcpClient::Request(
    HardwareAddress           hardware,
    bool                      acquire,
    std::string_view          server,
    std::uint16_t             serverPort,
    std::uint16_t             clientPort,
    std::chrono::milliseconds timeout,
    Net::StopToken           stop) {
    return RequestAsync(hardware, acquire, server, serverPort, clientPort, timeout, stop).get();
}

/**
 * @brief Run a DHCP transaction on the shared I/O reactor.
 * @param hardware Ethernet MAC address of the requesting interface.
 * @param acquire Whether to request the offered lease.
 * @param server Numeric IPv4 destination copied before returning.
 * @param serverPort Server DHCP port.
 * @param clientPort Local DHCP port, or zero for a temporary socket.
 * @param timeout Positive transaction deadline in milliseconds.
 * @param stop Optional cancellation token.
 * @return Future for the offered or acknowledged lease parameters.
 */
std::future<DhcpLease> DhcpClient::RequestAsync(
    HardwareAddress           hardware,
    bool                      acquire,
    std::string_view          server,
    std::uint16_t             serverPort,
    std::uint16_t             clientPort,
    std::chrono::milliseconds timeout,
    Net::StopToken           stop) {
    return Detail::SubmitFuture<DhcpLease>([&](auto completion) {
        StartRequest(hardware, acquire, server, serverPort, clientPort, timeout, stop, std::move(completion));
    });
}

/**
 * @brief Submit the operation and dispatch its result on the shared Net callback thread.
 * @param hardware Ethernet MAC address of the requesting interface.
 * @param acquire Whether to proceed from the offer to requesting the lease.
 * @param onComplete Owned callback for the completed outcome.
 * @param server Numeric IPv4 server address copied before returning.
 * @param serverPort Destination DHCP port.
 * @param clientPort Local DHCP port, or zero for a temporary socket.
 * @param timeout Positive deadline for the complete transaction, in milliseconds.
 * @param stop Optional cancellation token.
 * @return Future for callback dispatch.
 */
std::future<void> DhcpClient::RequestWithCallback(
    HardwareAddress hardware,
    bool acquire,
    AsyncCallback<DhcpLease> onComplete,
    std::string_view server,
    std::uint16_t serverPort,
    std::uint16_t clientPort,
    std::chrono::milliseconds timeout,
    Net::StopToken stop) {
    return Detail::SubmitCallback<DhcpLease>(std::move(onComplete), [&](auto completion) {
        StartRequest(hardware, acquire, server, serverPort, clientPort, timeout, stop, std::move(completion));
    });
}

/**
 * @brief Submit with the selected completion.
 * @param hardware Ethernet MAC address of the requesting interface.
 * @param acquire Whether to proceed from the offer to requesting the lease.
 * @param server Numeric IPv4 server address copied before returning.
 * @param serverPort Destination DHCP port.
 * @param clientPort Local DHCP port, or zero for a temporary socket.
 * @param timeout Positive deadline for the complete transaction, in milliseconds.
 * @param stop Optional cancellation token.
 * @param completion Owned result endpoint.
 */
void DhcpClient::StartRequest(
    HardwareAddress hardware,
    bool acquire,
    std::string_view server,
    std::uint16_t serverPort,
    std::uint16_t clientPort,
    std::chrono::milliseconds timeout,
    Net::StopToken stop,
    Detail::Completion<DhcpLease> completion) {
    RequestLease(hardware, acquire, std::string(server), serverPort, clientPort)
        .Start(std::move(completion), Detail::Deadline(timeout), stop);
}

}  // namespace Net
