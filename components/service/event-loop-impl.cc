/**
 * @file event-loop-impl.cc
 * @brief Drives native socket completions, protocol dispatch, and connection lifetime.
 */

#include "event-loop-impl.h"
#include "dns-wire.h"

#include "../../common/functional/scope-exit.h"
#include "../../common/strings/utf8.h"

#include <algorithm>
#include <climits>

namespace XOS::Service {
namespace {

using Clock                      = std::chrono::steady_clock;
constexpr auto kSweepInterval    = std::chrono::milliseconds(250);  ///< Stop and expiry resolution.
constexpr unsigned    kBatchSize = 64;                              ///< Completions per Poll call.
constexpr std::size_t kSendLimit = 2 * 1024 * 1024;                 ///< Queue plus in-flight bytes.
constexpr unsigned    kPortAttempts = 16;  ///< UDP conflicts on ephemeral ports.

/**
 * @brief Return total available bytes for the connection's pending output.
 * @param client Session with bounded output and in-flight writes.
 * @return Remaining output capacity in bytes.
 */
std::size_t Available(const Detail::Connection& client) {
    const auto queued = client.sending_ + client.output_.size();
    return queued < kSendLimit ? kSendLimit - queued : 0;
}

}  // namespace

/**
 * @brief Initialize the backend and retain a native failure for later API calls.
 * @param maxConnections Maximum number of streams to retain.
 * @param idleTimeout Duration without TCP transport progress before expiration.
 */
EventLoop::Impl::Impl(std::size_t maxConnections, std::chrono::milliseconds idleTimeout)
    : max_connections_(maxConnections), idle_timeout_(std::max(idleTimeout, idleTimeout.zero())) {
    try {
        backend_ = Detail::CreateBackend();
        if (!backend_) {
            start_error_ = std::make_error_code(std::errc::operation_not_supported);
        }
    } catch (const std::system_error& error) {
        start_error_ = error.code();
    }
}

/**
 * @brief Start TCP and, for DNS, bind its UDP companion before publishing the listener.
 * @param endpoint Borrowed requested endpoint.
 * @param listener Owned handler set.
 * @param tls Optional server credentials.
 * @return A listening identity and port, or the bind or submission error.
 */
ListenResult EventLoop::Impl::Listen(
    const Endpoint&    endpoint,
    Detail::Listener&& listener,
    const TlsOptions*  tls) {
    if (start_error_) {
        return {0, 0, start_error_};
    }
    if (dispatching_) {
        return {0, 0, std::make_error_code(std::errc::device_or_resource_busy)};
    }
    if (endpoint.address_.empty() || endpoint.address_.find('\0') != std::string_view::npos) {
        return {0, 0, std::make_error_code(std::errc::invalid_argument)};
    }

    std::error_code error;
    if (tls != nullptr) {
        listener.tls_ = Detail::MakeTls(*tls, error);
        if (error) {
            return {0, 0, error};
        }
    }
    // A TCP-assigned ephemeral port can already be in use over UDP.
    const unsigned attempts = endpoint.port_ == 0 && listener.dns_ ? kPortAttempts : 1;
    for (unsigned attempt = 0; attempt < attempts; ++attempt) {
        std::uintptr_t    tcp  = 0;
        std::uintptr_t    udp  = 0;
        std::uint16_t     port = 0;
        Common::ScopeExit rollback([&]() noexcept {
            backend_->Close(tcp);
            backend_->Close(udp);
            datagrams_.erase(udp);
            listeners_.erase(tcp);
        });
        error = backend_->Bind(endpoint, false, tcp, port);
        if (error) {
            return {0, 0, error};
        }
        if (listener.dns_) {
            error = backend_->Bind({port, endpoint.address_}, true, udp, port);
            if (error) {
                if (error == std::errc::address_in_use || error == std::errc::permission_denied) {
                    continue;
                }
                return {0, 0, error};
            }
            listener.udp_ = udp;
            datagrams_.emplace(udp, tcp);
            if ((error = backend_->Read(udp))) {
                return {0, 0, error};
            }
        }
        listeners_.emplace(tcp, std::move(listener));
        if ((error = backend_->Read(tcp))) {
            return {0, 0, error};
        }
        rollback.Release();
        return {tcp, port, {}};
    }
    return {0, 0, error};
}

/**
 * @brief Remove all socket state belonging to a particular listener.
 * @param id Listener identity.
 * @return True when the listener existed and could be removed.
 */
bool EventLoop::Impl::Close(std::uintptr_t id) noexcept {
    if (dispatching_) {
        return false;
    }
    const auto listener = listeners_.find(id);
    if (listener == listeners_.end()) {
        return false;
    }
    for (auto client = clients_.begin(); client != clients_.end();) {
        if (client->second.listener_ == id) {
            backend_->Close(client->first);
            client = clients_.erase(client);
        } else {
            ++client;
        }
    }
    const auto udp = listener->second.udp_;
    backend_->Close(id);
    backend_->Close(udp);
    datagrams_.erase(udp);
    listeners_.erase(listener);
    return true;
}

/**
 * @brief Validate and schedule a server-initiated WebSocket message.
 * @param id Upgraded stream identity.
 * @param payload Borrowed application bytes.
 * @param binary True if the application bytes are binary.
 * @return Empty when queued, or an error when the message cannot be queued.
 */
std::error_code EventLoop::Impl::Send(std::uintptr_t id, std::string_view payload, bool binary) {
    const auto found = clients_.find(id);
    if (found == clients_.end() || !found->second.upgraded_ || found->second.closing_) {
        return std::make_error_code(std::errc::not_connected);
    }
    auto& client = found->second;
    if (payload.size() > Detail::kWebSocketMessageLimit) {
        return std::make_error_code(std::errc::message_size);
    }
    if (!binary && !Common::IsValidUtf8(payload)) {
        return std::make_error_code(std::errc::illegal_byte_sequence);
    }
    if (payload.size() + 10 > Available(client)) {
        return std::make_error_code(std::errc::no_buffer_space);
    }
    client.output_.append(Detail::WriteWebSocketFrame(binary ? 2 : 1, payload));
    // Handlers may enqueue on the connection currently being processed. Dispatch advances it.
    // For sends to other connections, an already armed read is harmless while the write proceeds.
    if (!dispatching_) {
        if (const auto error = Advance(id, client)) {
            Drop(id, false);
            return error;
        }
    }
    return {};
}

/**
 * @brief Retire one batch of native work with one optional blocking wait.
 * @param timeout Initial wait in milliseconds, clamped to the backend's valid range.
 * @return Empty on success or a transport failure.
 */
std::error_code EventLoop::Impl::Poll(std::chrono::milliseconds timeout) {
    if (start_error_) {
        return start_error_;
    }
    if (dispatching_) {
        return std::make_error_code(std::errc::device_or_resource_busy);
    }
    dispatching_ = true;
    Common::ScopeExit reset([&]() noexcept { dispatching_ = false; });
    Expire();
    if (!clients_.empty() && idle_timeout_ != idle_timeout_.zero()) {
        timeout = std::min(timeout, kSweepInterval);
    }
    if (running_) {
        timeout = std::min(timeout, kSweepInterval);
    }
    bool first = true;
    for (unsigned index = 0; index < kBatchSize; ++index) {
        if (running_ && stop_.load(std::memory_order_relaxed)) {
            break;
        }
        Detail::IoEvent event;
        const int       wait = first ? static_cast<int>(std::clamp<std::chrono::milliseconds::rep>(
                                     timeout.count(), 0, INT_MAX))
                                     : 0;
        if (const auto error = backend_->Wait(wait, event)) {
            return error;
        }
        if (event.kind_ == Detail::IoEvent::Kind::NONE) {
            break;
        }
        first = false;
        if (const auto error = Dispatch(event)) {
            return error;
        }
    }
    // Flush application sends to sessions other than the one whose event was dispatched.
    for (auto iter = clients_.begin(); iter != clients_.end();) {
        const auto id     = iter->first;
        auto&      client = (iter++)->second;
        if (client.sending_ == 0 && !client.output_.empty()) {
            if (Advance(id, client)) {
                Drop(id, true);
            }
        }
    }
    return {};
}

/**
 * @brief Run the loop until stopped or until native networking fails.
 * @return Empty on a normal stop or a loop or initialization error.
 */
std::error_code EventLoop::Impl::Run() {
    if (start_error_) {
        return start_error_;
    }
    if (dispatching_ || running_) {
        return std::make_error_code(std::errc::device_or_resource_busy);
    }
    running_ = true;
    Common::ScopeExit reset([&]() noexcept {
        running_ = false;
        stop_.store(false, std::memory_order_relaxed);
    });
    while (!listeners_.empty() && !stop_.load(std::memory_order_relaxed)) {
        if (const auto error = Poll(kSweepInterval)) {
            return error;
        }
    }
    return {};
}

/**
 * @brief Process a native transport completion and schedule the next operation.
 * @param event Completion. Read event bytes may be consumed.
 * @return Empty on success or a listener failure.
 */
std::error_code EventLoop::Impl::Dispatch(Detail::IoEvent& event) {
    using Kind    = Detail::IoEvent::Kind;
    const auto id = event.socket_;
    if (event.kind_ == Kind::ACCEPT) {
        const auto next = backend_->Read(id);
        if (next || event.error_ || event.accepted_ == 0 || clients_.size() >= max_connections_) {
            backend_->Close(event.accepted_);
            return next ? next : event.error_;
        }
        const auto         clientId = event.accepted_;
        Common::ScopeExit  rollback([&]() noexcept {
            backend_->Close(clientId);
            clients_.erase(clientId);
        });
        Detail::Connection client{};
        client.listener_     = id;
        client.active_       = Clock::now();
        const auto& listener = listeners_.at(id);
        if (listener.tls_) {
            client.tls_ = listener.tls_->Start();
            if (!client.tls_) {
                return {};
            }
        }
        auto& saved = clients_.emplace(clientId, std::move(client)).first->second;
        if (!Advance(clientId, saved)) {
            rollback.Release();
        }
        return {};
    }

    const auto datagram = datagrams_.find(id);
    if (datagram != datagrams_.end()) {
        if (event.kind_ == Kind::READ && !event.error_) {
            std::string reply;
            try {
                reply = Detail::AnswerDns(event.data_, false, listeners_.at(datagram->second).dns_);
            } catch (...) {
                static_cast<void>(backend_->Read(id));
                throw;
            }
            if (!reply.empty() && !backend_->Write(id, std::move(reply))) {
                return {};
            }
        }
        return backend_->Read(id);
    }

    const auto found = clients_.find(id);
    if (found == clients_.end()) {
        return {};
    }
    auto&       client   = found->second;
    const auto& listener = listeners_.at(client.listener_);
    if (event.error_) {
        Drop(id, true);
        return {};
    }
    try {
        client.active_ = Clock::now();
        if (event.kind_ == Kind::WRITE) {
            client.sending_ = 0;
        } else {
            client.reading_ = false;
            if (event.data_.empty()) {
                client.closing_ = true;
            } else if (!client.closing_) {
                bool peerClosed = false;
                if (client.tls_) {
                    if (!client.tls_->Receive(event.data_, client.input_, peerClosed)) {
                        Drop(id, true);
                        return {};
                    }
                } else {
                    client.input_.append(event.data_);
                }
                if (listener.dns_) {
                    ProcessDns(client, listener.dns_);
                } else {
                    if (!client.upgraded_) {
                        ProcessHttp(id, client, listener);
                    }
                    if (client.upgraded_ && !client.closing_) {
                        ProcessWebSocket(id, client, listener.websocket_);
                    }
                }
                client.closing_ = client.closing_ || peerClosed;
            }
        }
        if (Advance(id, client) ||
            (client.closing_ && client.sending_ == 0 && client.output_.empty())) {
            Drop(id, true);
        }
    } catch (...) {
        Drop(id, false);
        throw;
    }
    return {};
}

/**
 * @brief Complete the HTTP exchange or upgrade it in place.
 * @param id Stream identity.
 * @param client Socket buffers and HTTP parser.
 * @param listener HTTP and WebSocket entry points.
 */
void EventLoop::Impl::ProcessHttp(
    std::uintptr_t          id,
    Detail::Connection&     client,
    const Detail::Listener& listener) {
    auto  status  = client.http_.Parse(client.input_);
    auto& request = client.http_.request_;
    if (status == 100) {
        client.output_.append("HTTP/1.1 100 Continue\r\n\r\n");
        status = client.http_.Parse(client.input_);
    }
    if (status == 0) {
        return;
    }
    HttpResponse response{};
    if (status != 200) {
        response.status_ = status;
    } else {
        if (listener.websocket_ && Detail::IsUpgrade(request)) {
            std::string upgrade;
            response.status_ = Detail::UpgradeWebSocket(request, upgrade);
            if (response.status_ == 101) {
                if (!listener.filter_ || listener.filter_(request)) {
                    client.output_.append(upgrade);
                    client.upgraded_ = true;
                    listener.websocket_(id, WebSocketEvent::OPEN, request.target_);
                    client.http_ = {};
                    return;
                }
                response.status_ = 403;
            }
        } else if (listener.http_) {
            response = listener.http_(request);
        } else {
            response.status_ = 426;
            response.headers_.emplace_back("Upgrade", "websocket");
        }
    }
    if (response.status_ == 426 && listener.websocket_) {
        response.headers_.emplace_back("Sec-WebSocket-Version", "13");
    }
    if (response.body_.size() > Available(client)) {
        response         = {};
        response.status_ = 500;
    }
    auto wire = Detail::SerializeHttp(response, request.method_ == "HEAD", request.version_);
    if (wire.size() > Available(client)) {
        response         = {};
        response.status_ = 500;
        wire             = Detail::SerializeHttp(response, false, request.version_);
    }
    client.output_.append(wire);
    client.closing_ = true;
    client.input_   = {};
    client.http_    = {};
}

/**
 * @brief Deliver complete messages and handle automatic controls and closing.
 * @param id Upgraded stream identity.
 * @param client WebSocket input and output queues.
 * @param handler Borrowed session event callback.
 */
void EventLoop::Impl::ProcessWebSocket(
    std::uintptr_t          id,
    Detail::Connection&     client,
    const WebSocketHandler& handler) {
    std::size_t offset = 0;
    std::string payload;
    while (offset < client.input_.size()) {
        const auto frame =
            Detail::ReadWebSocketFrame(client.websocket_, client.input_, offset, payload);
        if (frame < 0) {
            break;
        }
        if (frame == 1 || frame == 2) {
            handler(id, frame == 1 ? WebSocketEvent::TEXT : WebSocketEvent::BINARY, payload);
        } else if (frame == 9 || frame == 8 || frame >= 1000) {
            if (frame >= 1000) {
                payload.clear();
                Detail::AppendDns16(payload, static_cast<std::uint16_t>(frame));
            }
            if (payload.size() + 2 > Available(client)) {
                client.closing_ = true;
            } else {
                client.output_.append(Detail::WriteWebSocketFrame(frame == 9 ? 10 : 8, payload));
                client.closing_ = frame != 9;
            }
        }
        if (client.closing_) {
            client.input_ = {};
            return;
        }
    }
    client.input_.erase(0, offset);
}

/**
 * @brief Process all complete DNS requests already buffered on one TCP stream.
 * @param client Input and response queues for this connection.
 * @param handler Application callback for a DNS question.
 */
void EventLoop::Impl::ProcessDns(Detail::Connection& client, const DnsHandler& handler) {
    std::size_t offset = 0;
    while (client.input_.size() - offset >= 2) {
        const auto size = Detail::ReadDns16(client.input_, offset);
        if (size < 12) {
            client.closing_ = true;
            client.input_   = {};
            return;
        }
        if (client.input_.size() - offset - 2 < size) {
            break;
        }
        const auto packet = std::string_view(client.input_).substr(offset + 2, size);
        auto       answer = Detail::AnswerDns(packet, true, handler);
        offset += 2 + size;
        if (!answer.empty()) {
            if (answer.size() + 2 > Available(client)) {
                client.closing_ = true;
                client.input_   = {};
                return;
            }
            Detail::AppendDns16(client.output_, static_cast<std::uint16_t>(answer.size()));
            client.output_.append(answer);
        }
    }
    client.input_.erase(0, offset);
}

/**
 * @brief Schedule the next necessary operation while respecting send backpressure.
 * @param id Live stream identity.
 * @param client Client state.
 * @return Empty if no submission failed.
 */
std::error_code EventLoop::Impl::Advance(std::uintptr_t id, Detail::Connection& client) {
    if (client.sending_ == 0) {
        std::string wire;
        if (client.tls_) {
            if (!client.tls_->Prepare(client.output_, wire, client.closing_)) {
                return std::make_error_code(std::errc::protocol_error);
            }
        } else {
            wire = std::exchange(client.output_, {});
        }
        if (!wire.empty()) {
            const auto size = wire.size();
            if (const auto error = backend_->Write(id, std::move(wire))) {
                return error;
            }
            client.sending_ = size;
        }
    }
    if (client.sending_ == 0 && !client.closing_ && !client.reading_) {
        if (const auto error = backend_->Read(id)) {
            return error;
        }
        client.reading_ = true;
    }
    return {};
}

/**
 * @brief Retire a stream before optionally calling its close handler.
 * @param id Stream identity.
 * @param notify True to report WebSocket closure.
 */
void EventLoop::Impl::Drop(std::uintptr_t id, bool notify) {
    const auto found = clients_.find(id);
    if (found == clients_.end()) {
        return;
    }
    const auto listener = found->second.listener_;
    const auto upgraded = found->second.upgraded_;
    backend_->Close(id);
    clients_.erase(found);
    if (notify && upgraded) {
        listeners_.at(listener).websocket_(id, WebSocketEvent::CLOSE, {});
    }
}

/**
 * @brief Sweep idle TCP clients at fixed intervals without waiting for socket activity.
 */
void EventLoop::Impl::Expire() {
    const auto now = Clock::now();
    if (idle_timeout_ == idle_timeout_.zero() || now < next_sweep_) {
        return;
    }
    next_sweep_ = now + kSweepInterval;
    for (auto iter = clients_.begin(); iter != clients_.end();) {
        const auto id   = iter->first;
        const auto last = (iter++)->second.active_;
        if (std::chrono::duration_cast<std::chrono::milliseconds>(now - last) >= idle_timeout_) {
            Drop(id, true);
        }
    }
}

}  // namespace XOS::Service
