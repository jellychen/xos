/**
 * @file websocket.h
 * @brief Declares the local DevTools WebSocket server used by both JavaScript engines.
 */

#ifndef COMPONENTS_INTERPRETER_INSPECTOR_WEBSOCKET_H
#define COMPONENTS_INTERPRETER_INSPECTOR_WEBSOCKET_H

#include "websocket-peer.h"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <thread>

namespace XOS::Interpreter::Inspector {

/**
 * @brief Connects one interpreter to one local DevTools client at a time.
 * @details The interpreter thread constructs and destroys the server. The network
 * thread owns the accepted sockets and never enters the JavaScript engine.
 * Keep the generation from GetClient() with each command and its replies.
 * A reconnect invalidates the old generation and all of its queued messages.
 * @code
 * WebSocket server(0);
 * const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(1);
 * server.Wait(server.GetClient(), deadline);
 * const auto client = server.GetClient();
 * auto command = server.TakeMessage(client);
 * @endcode
 */
class WebSocket final {
public:

    /**
     * @brief Bind the loopback listener and start a single socket worker.
     * @param port Requested host-order IPv4 port, or zero for automatic selection.
     * @throws std::runtime_error If socket setup or random identifier generation fails.
     * @throws std::system_error If the network thread cannot start.
     * @throws std::bad_alloc If the server cannot allocate its URL or queues.
     */
    explicit WebSocket(std::uint16_t port);

    /**
     * @brief Drain queued replies for up to 100 ms and join the socket worker.
     * @pre The debugger session has stopped calling the server.
     */
    ~WebSocket();

    /**
     * @brief Read the port selected during binding.
     * @return Bound port in host byte order.
     */
    [[nodiscard]] std::uint16_t GetPort() const noexcept;

    /**
     * @brief Build the URL for this listener lifetime.
     * @return Owned loopback WebSocket URL.
     * @throws std::bad_alloc If the URL cannot be allocated.
     */
    [[nodiscard]] std::string GetWebSocketUrl() const;

    /**
     * @brief Read the active connection generation on the interpreter thread.
     * @return Nonzero client identity, or zero when disconnected.
     */
    [[nodiscard]] std::uint64_t GetClient() const;

    /**
     * @brief Block the interpreter until a command arrives or the connection changes.
     * @param client Last observed generation, or zero while waiting for attachment.
     * @param deadline Absolute steady-clock deadline, unchanged by spurious wakeups.
     */
    void Wait(std::uint64_t client, std::chrono::steady_clock::time_point deadline);

    /**
     * @brief Move a command onto the interpreter thread for dispatch.
     * @param client Expected nonzero connection generation.
     * @return Next owned message, or no value for an empty queue or obsolete session.
     */
    [[nodiscard]] std::optional<std::string> TakeMessage(std::uint64_t client);

    /**
     * @brief Queue a response for delivery by the socket worker.
     * @param client Generation that issued the command. Obsolete responses are ignored.
     * @param message UTF-8 response borrowed only until this call returns.
     * @details Overflow disconnects the slow client and discards pending messages.
     * @throws std::bad_alloc If copying a response into the bounded queue fails.
     */
    void Send(std::uint64_t client, std::string_view message);

private:

    /**
     * @brief In-place storage avoids moving live sockets while other peers connect.
     */
    using Slot = std::optional<Detail::WebSocketPeer>;

    /**
     * @brief Clear the active generation and both queues while holding the mutex.
     */
    void Reset() noexcept;

    /**
     * @brief Build a discovery document using the same endpoint as GetWebSocketUrl.
     * @return Owned JSON array containing the single target.
     * @throws std::bad_alloc If building the document fails.
     */
    [[nodiscard]] std::string BuildDiscovery() const;

    /**
     * @brief Route HTTP discovery and reserve the single client slot for a valid
     * upgrade.
     * @param peer HTTP peer owned by the network loop.
     * @param headers Borrowed HTTP header block, including the terminating blank line.
     * @throws std::bad_alloc If parsing or constructing a response exhausts memory.
     */
    void Handshake(Detail::WebSocketPeer& peer, std::string_view headers);

    /**
     * @brief Read and route every complete message from one peer.
     * @param peer Network-owned peer selected for a readable event.
     * @return False on a broken connection or oversized HTTP header.
     * @throws std::bad_alloc If the receive buffer or message queue cannot grow.
     */
    [[nodiscard]] bool Read(Detail::WebSocketPeer& peer);

    /**
     * @brief Enforce progress deadlines and stage at most one queued reply per pass.
     * @param peer Network-owned peer being considered for the next poll.
     * @return False if the connection expired or its generation is no longer active.
     * @throws std::bad_alloc If framing the reply fails.
     */
    [[nodiscard]] bool Prepare(Detail::WebSocketPeer& peer);

    /**
     * @brief Release one occupied peer slot without disturbing a newer debugger.
     * @param slot Occupied network-thread slot. Empty on return.
     */
    void Drop(Slot& slot);

    /**
     * @brief Multiplex pending handshakes, discovery requests and the active debugger.
     * @throws std::bad_alloc If a message cannot be buffered. Run releases any engine
     * wait.
     */
    void Serve();

    /**
     * @brief Contain worker failures and wake the interpreter before the thread exits.
     */
    void Run() noexcept;

    /**
     * @brief The listener owns the socket runtime until the worker has joined.
     */
    Detail::WebSocketEndpoint listener_;

    /**
     * @brief Bound port, target ID, request path and WebSocket address without the scheme.
     * @details These values are fixed before the network thread starts.
     */
    const std::uint16_t port_;
    const std::string   id_;
    const std::string   path_;
    const std::string   address_;

    /**
     * @brief Protect both mailboxes and wake the interpreter on input or a connection
     * change.
     */
    mutable std::mutex      mutex_;
    std::condition_variable changed_;

    /**
     * @brief Active generation or zero, followed by the last generation issued by this
     * server.
     */
    std::uint64_t client_     = 0;
    std::uint64_t generation_ = 0;

    /**
     * @brief Complete UTF-8 commands and replies, with separate counts of pending
     * payload bytes.
     */
    std::deque<std::string> requests_;
    std::deque<std::string> replies_;
    std::size_t             request_bytes_ = 0;
    std::size_t             reply_bytes_   = 0;

    /**
     * @brief Shutdown flag set by the interpreter and observed by the socket worker.
     */
    std::atomic<bool> stopping_ = false;

    /**
     * @brief Owns the network loop and all accepted sockets until shutdown.
     */
    std::thread network_;
};

}  // namespace XOS::Interpreter::Inspector

#endif  // COMPONENTS_INTERPRETER_INSPECTOR_WEBSOCKET_H
