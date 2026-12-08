/**
 * @file client.h
 * @brief Synchronous and asynchronous DHCPv4 offer and lease transactions.
 */

#ifndef NXR_NET_PROTOCOL_DHCP_CLIENT_H
#define NXR_NET_PROTOCOL_DHCP_CLIENT_H

#include "core/async-callback.h"
#include "core/stop-token.h"
#include "lease.h"

#include <array>
#include <chrono>
#include <future>
#include <string_view>

namespace Net {

/**
 * @brief Exchanges DHCPv4 messages for the caller's Ethernet interface.
 */
class DhcpClient final {
public:

    using HardwareAddress = std::array<std::uint8_t, 6>;

    /**
     * @brief Discover a DHCP offer or complete DISCOVER, OFFER, REQUEST and ACK.
     * @param hardware Ethernet MAC address of the requesting interface.
     * @param acquire Whether to request the offered lease after discovering it.
     * @param server Numeric IPv4 server address or the IPv4 broadcast address.
     * @param serverPort Destination DHCP port.
     * @param clientPort Local DHCP port, or zero for a temporary socket.
     * @param timeout Positive deadline for the complete transaction, in milliseconds.
     * @param stop Optional cancellation token.
     * @return Offer or acknowledged lease parameters.
     */
    [[nodiscard]] static DhcpLease Request(
        HardwareAddress           hardware,
        bool                      acquire,
        std::string_view          server     = "255.255.255.255",
        std::uint16_t             serverPort = 67,
        std::uint16_t             clientPort = 68,
        std::chrono::milliseconds timeout    = std::chrono::milliseconds{4000},
        Net::StopToken           stop       = {});

    /**
     * @brief Run a DHCPv4 transaction asynchronously.
     * @param hardware Ethernet MAC address of the requesting interface.
     * @param acquire Whether to proceed from the offer to requesting the lease.
     * @param server Numeric IPv4 server address copied before returning.
     * @param serverPort Destination DHCP port.
     * @param clientPort Local DHCP port, or zero for a temporary socket.
     * @param timeout Positive deadline for the complete transaction, in milliseconds.
     * @param stop Optional cancellation token.
     * @return Future for the offer or acknowledged lease parameters.
     */
    [[nodiscard]] static std::future<DhcpLease> RequestAsync(
        HardwareAddress           hardware,
        bool                      acquire,
        std::string_view          server     = "255.255.255.255",
        std::uint16_t             serverPort = 67,
        std::uint16_t             clientPort = 68,
        std::chrono::milliseconds timeout    = std::chrono::milliseconds{4000},
        Net::StopToken           stop       = {});

    /**
     * @brief Start the operation and report its outcome on the shared Net callback thread.
     * @param hardware Ethernet MAC address of the requesting interface.
     * @param acquire Whether to proceed from the offer to requesting the lease.
     * @param onComplete Owned callback for the completed outcome.
     * @param server Numeric IPv4 server address copied before returning.
     * @param serverPort Destination DHCP port.
     * @param clientPort Local DHCP port, or zero for a temporary socket.
     * @param timeout Positive deadline for the complete transaction, in milliseconds.
     * @param stop Optional cancellation token.
     * @return Future settled after the callback returns, carrying any operation or callback failure.
     */
    static std::future<void> RequestWithCallback(
        HardwareAddress hardware,
        bool acquire,
        AsyncCallback<DhcpLease> onComplete,
        std::string_view server = "255.255.255.255",
        std::uint16_t serverPort = 67,
        std::uint16_t clientPort = 68,
        std::chrono::milliseconds timeout = std::chrono::milliseconds{4000},
        Net::StopToken stop = {});

private:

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
    static void StartRequest(
        HardwareAddress hardware,
        bool acquire,
        std::string_view server,
        std::uint16_t serverPort,
        std::uint16_t clientPort,
        std::chrono::milliseconds timeout,
        Net::StopToken stop,
        Detail::Completion<DhcpLease> completion);
};

}  // namespace Net

#endif  // NXR_NET_PROTOCOL_DHCP_CLIENT_H
