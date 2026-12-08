/**
 * @file socket-transport.h
 * @brief Owns native UDP, TCP and accepted or connecting streams.
 */

#ifndef XOS_MEMBERLIST_BACKEND_SOCKET_TRANSPORT_H
#define XOS_MEMBERLIST_BACKEND_SOCKET_TRANSPORT_H

#include "socket-stream.h"
#include "worker-io.h"
#include "../transport.h"

#include <map>

namespace XOS::Memberlist::Detail {

/**
 * @brief Implements the portable transport interface with nonblocking sockets.
 */
class SocketTransport final : public Transport {
public:

    /**
     * @brief Adopts the bound UDP and TCP listeners.
     * @param udp Open datagram socket.
     * @param tcp Open listening socket.
     * @param wake Bound host-loopback socket for interrupting readiness waits.
     * @param wakeAddress Address of the wake socket.
     * @param advertised Address returned to the protocol.
     * @param familySize Socket address family size.
     * @param timeout Maximum time an inbound stream can remain open.
     */
    SocketTransport(
        Socket&&                  udp,
        Socket&&                  tcp,
        Socket&&                  wake,
        const Address&            wakeAddress,
        const Address&            advertised,
        std::uint8_t              familySize,
        std::chrono::milliseconds timeout);

    /**
     * @brief Retrieves the node's published endpoint.
     * @return Advertised address with bound port when unspecified.
     */
    [[nodiscard]] Address LocalAddress() const override;

    /**
     * @brief Sends one complete UDP packet.
     * @param destination Remote UDP address.
     * @param bytes Borrowed packet.
     * @return Zero or a native error.
     */
    [[nodiscard]] std::error_code Send(
        const Address&                destination,
        std::span<const std::uint8_t> bytes) override;

    /**
     * @brief Connects and queues an outgoing TCP frame.
     * @param destination Remote TCP address.
     * @param bytes Owned frame.
     * @param deadline Expiry time.
     * @param error Output error for immediate I/O failure.
     * @return Active stream ID or zero on failure.
     */
    [[nodiscard]] StreamId Dial(
        const Address&    destination,
        Bytes&&           bytes,
        Clock::time_point deadline,
        std::error_code&  error) override;

    /**
     * @brief Sets the output buffer on an inbound stream.
     * @param stream Inbound identifier.
     * @param bytes Reply to send before closing the socket.
     * @return True if the stream exists and accepted the response.
     */
    [[nodiscard]] bool Reply(StreamId stream, Bytes&& bytes) override;

    /**
     * @brief Releases the socket for one stream.
     * @param stream Stream identifier.
     */
    void Close(StreamId stream) override;

    /**
     * @brief Accepts and advances a bounded batch of socket work.
     * @param now Current monotonic time.
     * @return Transport events immediately ready to process.
     */
    [[nodiscard]] std::vector<Packet> Poll(Clock::time_point now) override;

    /**
     * @brief Appends readiness interests for the shared worker.
     * @param handles Destination for current listeners and streams.
     */
    void Collect(std::vector<WaitHandle>& handles) const;

    /**
     * @brief Wakes a waiting poll by signaling a private loopback socket.
     */
    void Wake() noexcept override;

private:

    /**
     * @brief Receives a bounded batch of UDP packets.
     * @param events Result buffer.
     */
    void ReceiveDatagrams(std::vector<Packet>& events);

    /**
     * @brief Accepts a bounded batch of TCP connections.
     * @param now Current monotonic time for new stream deadlines.
     */
    void AcceptStreams(Clock::time_point now);

    /**
     * @brief Checks aggregate memory available for another stream write.
     * @param size Requested buffer size.
     * @return True if the configured transport bound is respected.
     */
    bool CanQueue(std::size_t size) const;

    /**
     * @brief Listeners, advertised address, bound family size and inbound deadline.
     */
    Socket udp_;
    Socket tcp_;

    /**
     * @brief Private loopback socket used only to interrupt the readiness wait.
     */
    Socket  wake_;
    Address wake_address_;

    /**
     * @brief Effective advertised endpoint and native socket configuration.
     */
    Address                   advertised_;
    std::uint8_t              family_size_;
    std::chrono::milliseconds timeout_;

    /**
     * @brief Active streams and the next monotonic transport identifier.
     */
    std::map<StreamId, SocketStream> streams_;
    StreamId                         next_stream_ = 1;
};

}

#endif
