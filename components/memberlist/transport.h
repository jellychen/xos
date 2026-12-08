/**
 * @file transport.h
 * @brief Nonblocking platform transport contract for UDP and one-shot TCP exchanges.
 */

#ifndef XOS_MEMBERLIST_TRANSPORT_H
#define XOS_MEMBERLIST_TRANSPORT_H

#include "packet.h"

#include <memory>
#include <span>
#include <system_error>

namespace XOS::Memberlist {

/**
 * @brief Provides serialized, nonblocking I/O for a memberlist node.
 * @details The node owns the transport. Calls are serialized and can come from its worker
 *          or manual poll thread. Stream IDs cannot be reused while events are pending.
 */
class Transport {
public:

    /**
     * @brief Releases transport resources.
     */
    virtual ~Transport() = default;

    /**
     * @brief Returns the effective native or virtual advertised endpoint.
     * @return Numeric endpoint, with an assigned port.
     */
    [[nodiscard]] virtual Address LocalAddress() const = 0;

    /**
     * @brief Attempts to send one complete datagram immediately.
     * @param destination Remote UDP endpoint.
     * @param bytes Borrowed content valid for this call.
     * @return Zero on success or an error code.
     */
    [[nodiscard]] virtual std::error_code Send(
        const Address&                destination,
        std::span<const std::uint8_t> bytes) = 0;

    /**
     * @brief Starts one outgoing stream and queues its initial write.
     * @param destination Remote TCP endpoint.
     * @param bytes Owned message moved into the write queue.
     * @param deadline Maximum time allowed for this exchange.
     * @param error Output error when the operation cannot start.
     * @return Stream ID, or zero on immediate failure.
     */
    [[nodiscard]] virtual StreamId Dial(
        const Address&    destination,
        Bytes&&           bytes,
        Clock::time_point deadline,
        std::error_code&  error) = 0;

    /**
     * @brief Queues the response to an inbound stream.
     * @param stream Inbound stream identifier.
     * @param bytes Owned response moved into the write queue.
     * @return True if the response was queued.
     */
    [[nodiscard]] virtual bool Reply(StreamId stream, Bytes&& bytes) = 0;

    /**
     * @brief Closes one stream and discards pending traffic for it.
     * @param stream Identifier of the stream to close.
     */
    virtual void Close(StreamId stream) = 0;

    /**
     * @brief Collects immediately available transport events.
     * @param now Current monotonic time, used to expire native I/O.
     * @return Events in delivery order. Inbound streams first appear as DATA events.
     */
    [[nodiscard]] virtual std::vector<Packet> Poll(Clock::time_point now) = 0;

    /**
     * @brief Interrupts a worker readiness wait when local work is queued or stopped.
     */
    virtual void Wake() noexcept {
    }
};

/**
 * @brief Creates a nonblocking native UDP/TCP transport on supported targets.
 * @param bind Requested shared bind address and port.
 * @param advertise Optional override for the advertised address and port.
 * @param timeout Time before an accepted idle stream expires.
 * @param error Output error code.
 * @return Owned transport, or null on error.
 */
[[nodiscard]] std::unique_ptr<Transport> CreateNativeTransport(
    const Address&            bind,
    const Address&            advertise,
    std::chrono::milliseconds timeout,
    std::error_code&          error);

/**
 * @brief Resolves a host through the platform DNS or address resolver.
 * @param host Hostname or numeric IP literal.
 * @param port Host-order destination port.
 * @param error Output error code.
 * @return Numeric addresses. This operation may block on DNS.
 */
[[nodiscard]] std::vector<Address>
Resolve(std::string_view host, std::uint16_t port, std::error_code& error);

}

#endif
