/**
 * @file datagram.h
 * @brief Internal bounded UDP transport for transaction-oriented protocols.
 */

#ifndef NXR_NET_DETAIL_DATAGRAM_H
#define NXR_NET_DETAIL_DATAGRAM_H

#include "curl-support.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>

namespace Net::Detail {

/**
 * @brief Selects the interface for a link-local multicast request.
 */
struct DatagramMulticast {
    /**
     * @brief Optional numeric IPv4 address of the sending interface.
     */
    std::string_view ipv4_interface_;

    /**
     * @brief Native interface index for an IPv6 link-local destination.
     */
    std::uint32_t ipv6_interface_ = 0;
};

/**
 * @brief Owns a UDP socket for one numeric peer or one DHCP broadcast transaction.
 */
class Datagram final {
public:

    /**
     * @brief Open a UDP socket and configure an optional local port.
     * @param address Numeric IPv4 or IPv6 destination.
     * @param port Destination port.
     * @param localPort Optional local port, or zero to let the OS choose.
     * @param broadcast Whether to enable IPv4 broadcast and receive replies from any sender.
     * @param multicast Optional route for a multicast request that accepts unicast replies.
     */
    Datagram(
        std::string_view         address,
        std::uint16_t            port,
        std::uint16_t            localPort = 0,
        bool                     broadcast = false,
        const DatagramMulticast* multicast = nullptr);

    /**
     * @brief Release the socket.
     */
    ~Datagram();

    /**
     * @brief Send one datagram if the socket can write.
     * @param bytes UDP payload borrowed during the call.
     * @return True if the datagram was accepted, or false when the socket would block.
     */
    [[nodiscard]] bool TrySend(std::string_view bytes);

    /**
     * @brief Receive one complete datagram without waiting.
     * @return Owned payload or an empty optional if the socket would block.
     * @throws Error If the socket fails.
     */
    [[nodiscard]] std::optional<std::string> TryReceive();

    /**
     * @brief Read one datagram into reusable caller storage without waiting.
     * @param buffer Nonempty storage of at most 65,536 bytes.
     * @return Borrowed payload until buffer reuse, an empty view for an empty or discarded
     * oversized datagram, or an empty optional when more readiness is needed.
     * @throws std::invalid_argument If the buffer size is invalid.
     * @throws Error If the socket fails.
     */
    [[nodiscard]] std::optional<std::string_view> TryReceive(std::span<char> buffer);

    /**
     * @brief Borrow the native socket descriptor for polling.
     * @return Descriptor that remains valid while the datagram socket exists.
     */
    [[nodiscard]] curl_socket_t Handle() const noexcept;

private:

    struct Impl;

    /**
     * @brief Platform socket and destination state.
     */
    std::unique_ptr<Impl> impl_;
};

}  // namespace Net::Detail

#endif  // NXR_NET_DETAIL_DATAGRAM_H
