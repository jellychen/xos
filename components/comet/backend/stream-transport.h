/**
 * @file stream-transport.h
 * @brief Maps common stream operations to one selected transport.
 */

#ifndef XOS_COMET_BACKEND_STREAM_TRANSPORT_H
#define XOS_COMET_BACKEND_STREAM_TRANSPORT_H

#include "transport.h"

namespace XOS::Comet::Detail {

/**
 * @brief Worker-owned ordered stream transport.
 */
class Transport {
public:

    /**
     * @brief Destroy after Stop and after the native loop drains.
     */
    virtual ~Transport() = default;

    /**
     * @brief Listen asynchronously on a numeric endpoint.
     * @param address Bind address and port.
     * @param port Receives actual port.
     * @return Libuv status.
     */
    virtual int Listen(const sockaddr* address, std::uint16_t& port) = 0;

    /**
     * @brief Open a new outgoing connection.
     * @param id Fresh connection generation.
     * @param address Borrowed peer address.
     * @return Immediate libuv submission status.
     */
    virtual int Connect(std::uint64_t id, const sockaddr* address) = 0;

    /**
     * @brief Send an owned frame, preserving stream order.
     * @param id Live connection generation.
     * @param frame Shared wire data.
     * @param control Whether to permit use of the heartbeat and authentication reserve.
     * @return Immediate libuv status including local backpressure.
     */
    virtual int Send(std::uint64_t id, const Frame& frame, bool control = false) = 0;

    /**
     * @brief Stop dispatch for a connection and release it.
     * @param id Connection generation.
     * @param flush Let the final authentication rejection reach the peer when feasible.
     */
    virtual void Close(std::uint64_t id, bool flush = false) noexcept = 0;

    /**
     * @brief Pre-size transport indexes.
     * @param count Expected number of live peers.
     */
    virtual void Reserve(std::size_t count) = 0;

    /**
     * @brief Prevent new server peers without interrupting existing streams.
     */
    virtual void StopAccepting() noexcept = 0;

    /**
     * @brief Check whether any socket or conversation is still closing.
     * @return True when no managed peers remain.
     */
    virtual bool Empty() const noexcept = 0;

    /**
     * @brief Close all sockets and cancel transport deadlines.
     * @details A client can reuse the transport for a fresh connection round.
     */
    virtual void Stop() noexcept = 0;
};

/**
 * @brief Build a native TCP transport for this worker.
 * @param loop Borrowed I/O loop.
 * @param observer Borrowed connection callbacks.
 * @param maxPeers Connection limit.
 * @param maxQueued Maximum queued bytes per peer.
 * @param maxPending Combined pending send ceiling.
 * @return Transport owned by the endpoint.
 */
std::unique_ptr<Transport> MakeTcp(
    Loop&              loop,
    TransportObserver& observer,
    std::size_t        maxPeers,
    std::size_t        maxQueued,
    std::size_t        maxPending = 128 * 1024 * 1024);

/**
 * @brief Build a reliable KCP stream transport for this worker.
 * @param loop Borrowed I/O loop.
 * @param observer Borrowed connection callbacks.
 * @param maxPeers Connection limit.
 * @param maxQueued Maximum queued bytes per peer.
 * @param maxPending Combined pending send ceiling.
 * @return Transport owned by the endpoint.
 */
std::unique_ptr<Transport> MakeKcp(
    Loop&              loop,
    TransportObserver& observer,
    std::size_t        maxPeers,
    std::size_t        maxQueued,
    std::size_t        maxPending = 128 * 1024 * 1024);

/**
 * @brief Read the IP socket port in host byte order.
 * @param address IPv4 or IPv6 socket address.
 * @return Port, or zero for unsupported families.
 */
std::uint16_t Port(const sockaddr* address) noexcept;

/**
 * @brief Convert numeric IPv4 or IPv6 literals to a socket address.
 * @param host Null-terminated IP address.
 * @param port Port in host byte order.
 * @param address Receives storage for either family.
 * @return True for a valid numeric address.
 */
bool ParseAddress(const char* host, std::uint16_t port, sockaddr_storage& address) noexcept;

}  // namespace XOS::Comet::Detail

#endif
