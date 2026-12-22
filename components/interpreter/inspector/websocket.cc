/**
 * @file websocket.cc
 * @brief Routes local HTTP discovery and transfers DevTools messages between threads.
 */

#include "websocket.h"

#include "websocket-request.h"

#include <array>
#include <random>
#include <span>
#include <utility>

namespace XOS::Interpreter::Inspector {

namespace {

using namespace std::chrono_literals;
using Clock = std::chrono::steady_clock;

/**
 * @brief Limit queued messages independently of byte count and cap incomplete HTTP
 * headers.
 */
constexpr std::size_t kQueueLimit  = 1024;
constexpr std::size_t kHeaderLimit = 16 * 1024;

/**
 * @brief Discovery labels identify the engine compiled into this server.
 */
#if XOS_INTERPRETER_HAS_QUICKJS
constexpr char kTitle[] = "QuickJS Interpreter";
#else
constexpr char kTitle[] = "V8 Interpreter";
#endif

/**
 * @brief Hexadecimal target IDs and the loopback addresses published to DevTools.
 */
constexpr char kHexDigits[]       = "0123456789abcdef";
constexpr char kTargetPath[]      = "/devtools/page/";
constexpr char kLoopbackPrefix[]  = "127.0.0.1:";
constexpr char kWebSocketScheme[] = "ws://";

/**
 * @brief HTTP discovery routes accepted by the local listener.
 */
constexpr std::string_view kDiscoveryPath = "/json";
constexpr std::string_view kListPath      = "/json/list";
constexpr std::string_view kVersionPath   = "/json/version";

/**
 * @brief HTTP status lines without the protocol prefix or terminating CRLF.
 */
constexpr std::string_view kOk               = "200 OK";
constexpr std::string_view kBadRequest       = "400 Bad Request";
constexpr std::string_view kForbidden        = "403 Forbidden";
constexpr std::string_view kNotFound         = "404 Not Found";
constexpr std::string_view kMethodNotAllowed = "405 Method Not Allowed";
constexpr std::string_view kConflict         = "409 Conflict";

/**
 * @brief The computed accept key completes the upgrade response before the blank line.
 */
constexpr char kUpgradeResponse[] =
    "HTTP/1.1 101 Switching Protocols\r\n"
    "Upgrade: websocket\r\n"
    "Connection: Upgrade\r\n"
    "Sec-WebSocket-Accept: ";
constexpr std::string_view kHeaderEnd = "\r\n\r\n";

/**
 * @brief Discovery JSON surrounding the generated ID, engine label and debugger URLs.
 */
constexpr char kTargetStart[]       = R"([{"id":")";
constexpr char kTargetTitle[]       = R"(","type":"node","title":")";
constexpr char kTargetDescription[] = R"(","description":")";
constexpr char kFrontendUrl[]       = R"(","url":"","devtoolsFrontendUrl":")"
                                      "devtools://devtools/bundled/js_app.html?v8only=true&ws=";
constexpr char kDebuggerUrl[]       = R"(","webSocketDebuggerUrl":")";
constexpr char kTargetEnd[]         = R"("}])";
constexpr char kVersionStart[]      = R"({"Browser":")";
constexpr char kVersionEnd[]        = R"(","Protocol-Version":"1.3"})";

/**
 * @brief Generate an independent URL identifier for each listener lifetime.
 * @return Thirty-two lowercase hexadecimal digits owned by the caller.
 * @throws std::exception If the system random source or string allocation fails.
 */
[[nodiscard]] std::string NewTargetId() {
    /*
     * Each output character carries four random bits.
     */
    std::random_device source;
    std::string        id(32, '0');
    for (auto& digit : id) {
        digit = kHexDigits[source() & 15];
    }
    return id;
}

/**
 * @brief Remove a message while updating the queue byte count under the caller's lock.
 * @param queue Nonempty queue owned by this server.
 * @param bytes Sum of all queued payload lengths in bytes.
 * @return Ownership of the oldest message.
 */
[[nodiscard]] std::string Pop(std::deque<std::string>& queue, std::size_t& bytes) noexcept {
    /*
     * Moving before removal preserves the payload without another allocation.
     */
    auto value = std::move(queue.front());
    queue.pop_front();
    bytes -= value.size();
    return value;
}

}  // namespace

/**
 * @brief Bind the local port before publishing its URL to the socket worker.
 * @param port Requested host-order IPv4 port, or zero for automatic selection.
 * @throws std::runtime_error If socket setup or random identifier generation fails.
 * @throws std::system_error If the network thread cannot start.
 * @throws std::bad_alloc If the server cannot allocate its URL or queues.
 */
WebSocket::WebSocket(std::uint16_t port)
    : port_(listener_.Listen(port)),
      id_(NewTargetId()),
      path_(kTargetPath + id_),
      address_(kLoopbackPrefix + std::to_string(port_) + path_) {
    /*
     * Start only after every member is initialized, including both empty queues.
     */
    network_ = std::thread([this] { Run(); });
}

/**
 * @brief Join the network thread while its listener and message queues are still alive.
 * @pre The debugger session has stopped calling the server.
 */
WebSocket::~WebSocket() {
    stopping_ = true;
    network_.join();
}

/**
 * @brief Read the port selected during binding.
 * @return Bound port in host byte order.
 */
std::uint16_t WebSocket::GetPort() const noexcept {
    return port_;
}

/**
 * @brief Build the URL for this listener lifetime.
 * @return Owned loopback WebSocket URL.
 * @throws std::bad_alloc If the URL cannot be allocated.
 */
std::string WebSocket::GetWebSocketUrl() const {
    return kWebSocketScheme + address_;
}

/**
 * @brief Read the active connection generation on the interpreter thread.
 * @return Nonzero client identity, or zero when disconnected.
 */
std::uint64_t WebSocket::GetClient() const {
    /*
     * Synchronize the identity read with connection handoff.
     */
    std::lock_guard lock(mutex_);
    return client_;
}

/**
 * @brief Block the interpreter until a command arrives or the connection changes.
 * @param client Last observed generation, or zero while waiting for attachment.
 * @param deadline Absolute steady-clock deadline, unchanged by spurious wakeups.
 */
void WebSocket::Wait(std::uint64_t client, std::chrono::steady_clock::time_point deadline) {
    /*
     * The predicate handles arrivals between the engine poll and this wait.
     */
    std::unique_lock lock(mutex_);
    changed_.wait_until(lock, deadline, [&] { return client_ != client || !requests_.empty(); });
}

/**
 * @brief Move a command onto the interpreter thread for dispatch.
 * @param client Expected nonzero connection generation.
 * @return Next owned message, or no value for an empty queue or obsolete session.
 */
std::optional<std::string> WebSocket::TakeMessage(std::uint64_t client) {
    /*
     * Identity and message are checked atomically to isolate reconnects.
     */
    std::lock_guard lock(mutex_);
    if (!client || client != client_ || requests_.empty()) {
        return std::nullopt;
    }
    return Pop(requests_, request_bytes_);
}

/**
 * @brief Copy a response into the active generation's outbound queue.
 * @param client Generation that issued the command. Obsolete responses are ignored.
 * @param message UTF-8 response borrowed only until this call returns.
 * @throws std::bad_alloc If copying a response into the bounded queue fails.
 */
void WebSocket::Send(std::uint64_t client, std::string_view message) {
    /*
     * A stalled peer must not block the engine or receive an incomplete message
     * stream.
     */
    std::lock_guard lock(mutex_);
    if (!client || client != client_) {
        return;
    }
    if (replies_.size() >= kQueueLimit || message.size() > Detail::kWebSocketBytes - reply_bytes_) {
        Reset();
        return;
    }
    replies_.emplace_back(message);
    reply_bytes_ += message.size();
}

/**
 * @brief Clear the active generation and both queues while holding the mutex.
 */
void WebSocket::Reset() noexcept {
    client_ = 0;
    requests_.clear();
    replies_.clear();
    request_bytes_ = reply_bytes_ = 0;
    changed_.notify_all();
}

/**
 * @brief Build a discovery document using the same endpoint as GetWebSocketUrl.
 * @return Owned JSON array containing the single target.
 * @throws std::bad_alloc If building the document fails.
 */
std::string WebSocket::BuildDiscovery() const {
    return kTargetStart + id_ + kTargetTitle + kTitle + kTargetDescription + kTitle + kFrontendUrl +
           address_ + kDebuggerUrl + kWebSocketScheme + address_ + kTargetEnd;
}

/**
 * @brief Route HTTP discovery and reserve the single client slot for a valid
 * upgrade.
 * @param peer HTTP peer owned by the network loop.
 * @param headers Borrowed HTTP header block, including the terminating blank line.
 * @throws std::bad_alloc If parsing or constructing a response exhausts memory.
 */
void WebSocket::Handshake(Detail::WebSocketPeer& peer, std::string_view headers) {
    /*
     * Validate the authority before exposing the private target path.
     */
    Detail::WebSocketRequest request;
    if (!request.Parse(headers)) {
        return peer.Reply(kBadRequest);
    }
    if (!request.IsLocal(port_)) {
        return peer.Reply(kForbidden);
    }
    if (!request.IsGet()) {
        return peer.Reply(kMethodNotAllowed);
    }

    /*
     * Discovery remains available while a debugger is already attached.
     */
    const auto path = request.GetPath();
    if (path == kDiscoveryPath || path == kListPath) {
        return peer.Reply(kOk, BuildDiscovery());
    }
    if (path == kVersionPath) {
        return peer.Reply(kOk, std::string(kVersionStart) + kTitle + kVersionEnd);
    }
    if (path != path_) {
        return peer.Reply(kNotFound);
    }

    /*
     * Only a valid version 13 upgrade can reserve the debugger slot.
     */
    const auto acceptKey = request.GetAcceptKey();
    if (acceptKey.empty()) {
        return peer.Reply(kBadRequest);
    }

    /*
     * Publish the generation only after the handshake is buffered. Prepare sends
     * that response before taking any protocol replies from the engine queue.
     */
    std::lock_guard lock(mutex_);
    if (client_) {
        return peer.Reply(kConflict);
    }
    peer.output_ = kUpgradeResponse + acceptKey;
    peer.output_.append(kHeaderEnd);
    peer.id_ = client_ = ++generation_;
    changed_.notify_all();
}

/**
 * @brief Read and route every complete message from one peer.
 * @param peer Network-owned peer selected for a readable event.
 * @return False on a broken connection or oversized HTTP header.
 * @throws std::bad_alloc If the receive buffer or message queue cannot grow.
 */
bool WebSocket::Read(Detail::WebSocketPeer& peer) {
    if (!peer.Read()) {
        return false;
    }
    if (!peer.id_) {
        /*
         * A request and the first masked frame may arrive together. Consume only the
         * header.
         */
        const auto end = peer.input_.find(kHeaderEnd);
        if (end == std::string::npos) {
            return peer.input_.size() < kHeaderLimit;
        }

        /*
         * Include the blank line in both the size check and the consumed byte count.
         */
        const auto headerSize = end + kHeaderEnd.size();
        if (headerSize > kHeaderLimit) {
            return false;
        }
        Handshake(peer, std::string_view(peer.input_).substr(0, headerSize));
        peer.input_.erase(0, headerSize);
        if (peer.closing_) {
            return true;
        }
    }

    /*
     * Process coalesced frames in order until the next one needs more bytes.
     */
    while (auto message = peer.NextMessage()) {
        /*
         * Never publish a message after an outbound overflow invalidated the session.
         */
        std::lock_guard lock(mutex_);
        if (client_ != peer.id_) {
            return false;
        }
        if (requests_.size() >= kQueueLimit ||
            message->size() > Detail::kWebSocketBytes - request_bytes_) {
            peer.Close(1009);
            break;
        }
        requests_.push_back(std::move(*message));
        request_bytes_ += requests_.back().size();
        changed_.notify_all();
    }
    return true;
}

/**
 * @brief Enforce progress deadlines and stage at most one queued reply per pass.
 * @param peer Network-owned peer being considered for the next poll.
 * @return False if the connection expired or its generation is no longer active.
 * @throws std::bad_alloc If framing the reply fails.
 */
bool WebSocket::Prepare(Detail::WebSocketPeer& peer) {
    /*
     * Bound pending HTTP handshakes and blocked writers, but permit idle
     * debuggers.
     */
    const auto now = Clock::now();
    if (!peer.id_ && now - peer.opened_ > 2s) {
        return false;
    }
    if (!peer.output_.empty() && now - peer.progress_ > 5s) {
        return false;
    }
    if (!peer.id_ || peer.closing_) {
        return true;
    }

    /*
     * Extract ownership under the lock, then encode outside the critical section.
     */
    std::string message;
    {
        /*
         * Do not interleave a new reply with a partially written frame.
         */
        std::lock_guard lock(mutex_);
        if (client_ != peer.id_) {
            return false;
        }
        if (!peer.output_.empty() || replies_.empty()) {
            return true;
        }
        message = Pop(replies_, reply_bytes_);
    }
    peer.SendText(message);
    return true;
}

/**
 * @brief Release one occupied peer slot without disturbing a newer debugger.
 * @param slot Occupied network-thread slot. Empty on return.
 */
void WebSocket::Drop(Slot& slot) {
    if (slot->id_) {
        /*
         * Discard messages only if this was still the active connection.
         */
        std::lock_guard lock(mutex_);
        if (client_ == slot->id_) {
            Reset();
        }
    }
    slot.reset();
}

/**
 * @brief Multiplex pending handshakes, discovery requests and the active debugger.
 * @throws std::bad_alloc If buffering fails. Run wakes any waiting engine on exit.
 */
void WebSocket::Serve() {
    /*
     * Stable slots own the sockets. Each event points to one slot or to the
     * listener.
     */
    std::array<Slot, Detail::kWebSocketEvents - 1>               slots;
    std::array<Detail::WebSocketEvent, Detail::kWebSocketEvents> events;
    std::array<Slot*, Detail::kWebSocketEvents>                  owners;

    /*
     * Shutdown stops accepting clients and allows a short interval for final CDP
     * replies.
     */
    auto deadline = Clock::time_point::max();
    while (Clock::now() < deadline) {
        /*
         * Only the network thread changes the slot map during a polling cycle.
         */
        const bool draining = stopping_.load();
        if (draining && deadline == Clock::time_point::max()) {
            deadline = Clock::now() + 100ms;
        }

        /*
         * Track occupied events, one free accept slot and the debugger's latency
         * requirements.
         */
        std::size_t count    = 0;
        Slot*       freeSlot = nullptr;
        bool        active   = false;
        for (auto& slot : slots) {
            if (slot && !Prepare(*slot)) {
                Drop(slot);
            }
            if (!slot) {
                freeSlot = &slot;
                continue;
            }
            if (draining && slot->output_.empty()) {
                continue;
            }
            active          = active || slot->id_ != 0;
            owners[count]   = &slot;
            events[count++] = {
                &slot->socket_, !slot->closing_ && !draining, !slot->output_.empty()};
        }

        /*
         * Omit the listener at capacity and during shutdown. No remaining work ends the drain.
         */
        if (!draining && freeSlot) {
            owners[count]   = nullptr;
            events[count++] = {&listener_, true, false};
        }
        if (!count) {
            return;
        }

        /*
         * A short poll bounds response latency without busy-waiting for engine
         * messages.
         */
        const int ready = Detail::WebSocketEndpoint::Poll(
            std::span(events).first(count), active || draining ? 5 : 40);
        if (ready < 0) {
            return;
        }
        if (!ready) {
            continue;
        }

        /*
         * Service each ready peer once before the next pass so no single stream monopolizes I/O.
         */
        for (std::size_t i = 0; i < count; ++i) {
            /*
             * The listener has no peer slot until accept succeeds.
             */
            const auto& event = events[i];
            if (!event.failed_ && !event.readable_ && !event.writable_) {
                continue;
            }
            if (!owners[i]) {
                if (event.failed_ || !freeSlot) {
                    return;
                }
                if (!listener_.Accept(freeSlot->emplace().socket_)) {
                    freeSlot->reset();
                }
                continue;
            }

            /*
             * Short-circuit on read failure to avoid writing through a closed socket.
             */
            auto& slot = *owners[i];
            if (event.failed_ || (event.readable_ && !Read(*slot)) ||
                (event.writable_ && !slot->Write())) {
                Drop(slot);
            }
        }
    }
}

/**
 * @brief Contain worker failures and wake the interpreter before the thread exits.
 */
void WebSocket::Run() noexcept {
    try {
        Serve();
    } catch (...) {
        /*
         * No exception can cross the thread boundary. Reset below releases a paused script.
         */
    }

    /*
     * The network loop has already released all peers on both exit paths.
     */
    std::lock_guard lock(mutex_);
    Reset();
}

}  // namespace XOS::Interpreter::Inspector
