/**
 * @file event-loop-impl.cc
 * @brief Drives native socket completions, protocol dispatch, and connection lifetime.
 */

#include "event-loop-impl.h"
#include "protocol/dns/dns-wire.h"
#include "protocol/ntp/ntp.h"

#include "common/functional/scope-exit.h"
#include "common/strings/ascii.h"
#include "common/strings/utf8.h"

#include <algorithm>
#include <climits>

namespace XOS::Service {
namespace {

using Clock = std::chrono::steady_clock;
/**
 * @brief Idle expiry and listener retry resolution.
 */
constexpr auto kSweepInterval = std::chrono::milliseconds(250);
/**
 * @brief Completions per Poll call.
 */
constexpr unsigned kBatchSize = 64;
/**
 * @brief Queue plus in-flight bytes.
 */
constexpr std::size_t kSendLimit = 2 * 1024 * 1024;
/**
 * @brief UDP conflicts on ephemeral ports.
 */
constexpr unsigned kPortAttempts = 16;

/**
 * @brief Normalize missing kernel and socket capabilities at the public API boundary.
 * @param error Backend startup, bind, or queue error.
 * @return A portable unsupported result or the original operational error.
 */
std::error_code TransportError(std::error_code error) noexcept {
    if (error == std::errc::function_not_supported || error == std::errc::not_supported ||
        error == std::errc::protocol_not_supported ||
        error == std::errc::address_family_not_supported) {
        return std::make_error_code(std::errc::operation_not_supported);
    }
    return error;
}

/**
 * @brief Distinguish listener handles even after an event loop has been destroyed.
 * @return A nonzero identity for the new loop.
 */
std::uintptr_t NextLoopId() noexcept {
    static std::atomic<std::uintptr_t> next{1};
    const auto id = next.fetch_add(1, std::memory_order_relaxed);
    return id == 0 ? next.fetch_add(1, std::memory_order_relaxed) : id;
}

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
    : loop_id_(NextLoopId()),
      max_connections_(maxConnections),
      idle_timeout_(std::max(idleTimeout, idleTimeout.zero())) {
    try {
        backend_ = Detail::CreateBackend();
        if (!backend_) {
            start_error_ = std::make_error_code(std::errc::operation_not_supported);
        }
    } catch (const std::system_error& error) {
        start_error_ = TransportError(error.code());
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
    auto bindEndpoint = endpoint;
    auto& address = bindEndpoint.address_;
    if (Common::EqualsIgnoreAsciiCase(address, "localhost")) {
        address = "127.0.0.1";
    } else if (address.size() > 2 && address.front() == '[' && address.back() == ']' &&
               address.find(':') != address.npos) {
        address = address.substr(1, address.size() - 2);
    }
    if (address.empty() || address.find('\0') != address.npos) {
        return {0, 0, std::make_error_code(std::errc::invalid_argument)};
    }

    std::error_code error;
    if (tls != nullptr) {
        listener.tls_ = Detail::MakeTls(*tls, error);
        if (!listener.tls_ || error) {
            return {0, 0, error ? error : std::make_error_code(std::errc::protocol_error)};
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
            datagrams_.erase(tcp);
            listeners_.erase(tcp);
        });
        error = backend_->Bind(bindEndpoint, listener.ntp_.has_value(), tcp, port);
        if (error) {
            return {0, 0, TransportError(error)};
        }
        if (listener.dns_) {
            error = backend_->Bind({port, address}, true, udp, port);
            if (error) {
                if (error == std::errc::address_in_use || error == std::errc::permission_denied) {
                    continue;
                }
                return {0, 0, TransportError(error)};
            }
            listener.udp_ = udp;
            datagrams_.emplace(udp, tcp);
            if ((error = backend_->Read(udp))) {
                return {0, 0, TransportError(error)};
            }
        }
        if (listener.ntp_) {
            listener.udp_ = tcp;
            datagrams_.emplace(tcp, tcp);
        }
        listeners_.emplace(tcp, std::move(listener));
        if ((error = backend_->Read(tcp))) {
            return {0, 0, TransportError(error)};
        }
        const ListenResult result{tcp, port, {}, loop_id_};
        if (startup_batch_) {
            startup_batch_->push_back(result);
        }
        rollback.Release();
        return result;
    }
    return {0, 0, error};
}

/**
 * @brief Remove all socket state belonging to a particular listener.
 * @param id Listener identity.
 * @return True when the listener existed and could be removed.
 */
bool EventLoop::Impl::Close(std::uintptr_t id) noexcept {
    if (dispatching_ || startup_batch_) {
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
    if (udp != id) {
        backend_->Close(udp);
    }
    datagrams_.erase(udp);
    rearm_.erase(id);
    rearm_.erase(udp);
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
#if XOS_SERVICE_WEBSOCKET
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
    // Defer writes requested by callbacks so dispatch can finish using the current session.
    if (dispatching_ && !client.deferred_write_) {
        deferred_writes_.push_back(id);
        client.deferred_write_ = true;
    }
    client.output_.append(Detail::WriteWebSocketFrame(binary ? 2 : 1, payload));
    if (!dispatching_) {
        if (const auto error = Advance(id, client)) {
            Drop(id, false);
            return error;
        }
    }
    return {};
#else
    static_cast<void>(id);
    static_cast<void>(payload);
    static_cast<void>(binary);
    return std::make_error_code(std::errc::operation_not_supported);
#endif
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
    if (dispatching_ || startup_batch_) {
        return std::make_error_code(std::errc::device_or_resource_busy);
    }
    dispatching_ = true;
    Common::ScopeExit reset([&]() noexcept { dispatching_ = false; });
    Expire();
    const auto now = Clock::now();
    for (auto iter = rearm_.begin(); iter != rearm_.end();) {
        const auto current = iter++;
        if (current->second <= now) {
            const auto error = backend_->Read(current->first);
            if (error) {
                current->second = now + kSweepInterval;
            } else {
                rearm_.erase(current);
                continue;
            }
        }
        const auto wait = std::chrono::ceil<std::chrono::milliseconds>(current->second - now);
        timeout         = std::min(timeout, wait);
    }
    if (!clients_.empty() && idle_timeout_ != idle_timeout_.zero()) {
        timeout = std::min(timeout, kSweepInterval);
    }
    if (!deferred_writes_.empty()) {
        timeout = std::chrono::milliseconds::zero();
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
            return TransportError(error);
        }
        if (event.kind_ == Detail::IoEvent::Kind::NONE) {
            break;
        }
        first = false;
        Dispatch(event);
    }
    // Only visit sessions queued by handlers. The dispatch that queued a send may
    // already have advanced it or closed the socket.
    while (!deferred_writes_.empty()) {
        const auto id = deferred_writes_.back();
        deferred_writes_.pop_back();
        const auto found = clients_.find(id);
        if (found == clients_.end()) {
            continue;
        }
        auto& client           = found->second;
        client.deferred_write_ = false;
        if (client.sending_ == 0 && !client.output_.empty()) {
            if (const auto error = Advance(id, client)) {
                Drop(id, true);
                Report(id, error);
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
    if (dispatching_ || running_ || startup_batch_) {
        return std::make_error_code(std::errc::device_or_resource_busy);
    }
    running_ = true;
    Common::ScopeExit reset([&]() noexcept {
        running_ = false;
        stop_.store(false, std::memory_order_relaxed);
    });
    while (!listeners_.empty() && !stop_.load(std::memory_order_relaxed)) {
        if (const auto error = Poll(std::chrono::milliseconds::max())) {
            return error;
        }
    }
    return {};
}

/**
 * @brief Process a native transport completion and schedule the next operation.
 * @param event Completion. Read event bytes may be consumed.
 */
void EventLoop::Impl::Dispatch(Detail::IoEvent& event) {
    using Kind    = Detail::IoEvent::Kind;
    const auto id = event.socket_;
    if (event.kind_ == Kind::ACCEPT) {
        Rearm(id, event.error_);
        if (event.error_ || event.accepted_ == 0 || clients_.size() >= max_connections_) {
            backend_->Close(event.accepted_);
            return;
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
                Report(clientId, std::make_error_code(std::errc::protocol_error));
                return;
            }
        }
        if (listener.ssh_) {
            client.ssh_ = listener.ssh_->Start();
            if (!client.ssh_) {
                Report(clientId, std::make_error_code(std::errc::protocol_error));
                return;
            }
            client.output_.assign(Detail::kSshIdentification).append("\r\n");
        }
        Greet(client, listener);
        auto& saved = clients_.emplace(clientId, std::move(client)).first->second;
        if (const auto error = Advance(clientId, saved)) {
            Report(clientId, error);
        } else {
            rollback.Release();
        }
        return;
    }

    const auto datagram = datagrams_.find(id);
    if (datagram != datagrams_.end()) {
        const auto listenerId = datagram->second;
        if (event.kind_ == Kind::READ) {
            if (event.error_) {
                Rearm(id, event.error_);
                return;
            }
            std::string reply;
            try {
                const auto& listener = listeners_.at(listenerId);
#if XOS_SERVICE_NTP
                if (listener.ntp_) {
                    reply = Detail::AnswerNtp(
                        event.data_, std::chrono::system_clock::now(), *listener.ntp_);
                }
#endif
#if XOS_SERVICE_DNS
                if (listener.dns_) {
                    reply = Detail::AnswerDns(event.data_, false, listener.dns_);
                }
#endif
                static_cast<void>(listener);
            } catch (const std::system_error& error) {
                Report(listenerId, error.code());
            } catch (...) {
                Report(listenerId, std::make_error_code(std::errc::operation_canceled));
            }
            if (!reply.empty()) {
                const auto error = backend_->Write(id, std::move(reply));
                if (!error) {
                    return;
                }
                Report(listenerId, error);
            }
        } else if (event.error_) {
            Report(listenerId, event.error_);
        }
        Rearm(id);
        return;
    }

    const auto found = clients_.find(id);
    if (found == clients_.end()) {
        return;
    }
    auto&       client   = found->second;
    const auto& listener = listeners_.at(client.listener_);
    if (event.error_) {
        Drop(id, true);
        Report(id, event.error_);
        return;
    }
    client.active_ = Clock::now();
    if (event.kind_ == Kind::WRITE_PROGRESS) {
        return;
    }
    try {
        if (event.kind_ == Kind::WRITE) {
            client.sending_ = 0;
            if (client.ssh_ && !client.closing_) {
                client.closing_ = client.ssh_->Process(client.input_, client.output_);
            }
#if XOS_SERVICE_HTTP
            if (listener.http_ && !client.closing_ && !client.upgraded_ &&
                client.output_.empty() && !client.input_.empty()) {
                // A pipelined request waits until the preceding response reaches the transport.
                ProcessWeb(id, client, listener);
            }
#endif
        } else {
            client.reading_ = false;
            if (event.data_.empty()) {
                client.closing_ = true;
            } else if (!client.closing_) {
                bool peerClosed = false;
                if (client.tls_) {
                    if (!client.tls_->Receive(event.data_, client.input_, peerClosed)) {
                        Drop(id, true);
                        Report(id, std::make_error_code(std::errc::protocol_error));
                        return;
                    }
                } else {
                    client.input_.append(event.data_);
                }
                Greet(client, listener);
                if (client.ssh_) {
                    client.closing_ = client.ssh_->Process(client.input_, client.output_);
                } else
#if XOS_SERVICE_SMTP
                    if (listener.mail_) {
                    if (client.mail_ready_) {
                        client.closing_ = Detail::ProcessSmtp(
                            client.smtp_,
                            client.input_,
                            client.output_,
                            listener.mail_,
                            listener.recipients_);
                    }
                } else
#endif
#if XOS_SERVICE_IMAP || XOS_SERVICE_POP3
                    if (listener.mailbox_) {
                    if (client.mail_ready_) {
#if XOS_SERVICE_IMAP && XOS_SERVICE_POP3
                        client.closing_ = listener.imap_ ? Detail::ProcessImap(
                                                               client.mailbox_,
                                                               client.input_,
                                                               client.output_,
                                                               listener.mailbox_)
                                                         : Detail::ProcessPop3(
                                                               client.mailbox_,
                                                               client.input_,
                                                               client.output_,
                                                               listener.mailbox_);
#elif XOS_SERVICE_IMAP
                        client.closing_ = Detail::ProcessImap(
                            client.mailbox_, client.input_, client.output_, listener.mailbox_);
#else
                        client.closing_ = Detail::ProcessPop3(
                            client.mailbox_, client.input_, client.output_, listener.mailbox_);
#endif
                    }
                } else
#endif
#if XOS_SERVICE_MQTT
                    if (listener.mqtt_) {
                    client.closing_ = Detail::ProcessMqtt(
                        client.mqtt_,
                        client.input_,
                        client.output_,
                        listener.mqtt_auth_,
                        [&](std::string_view topic, std::string_view bytes) {
                            Publish(client.listener_, topic, bytes);
                        });
                } else
#endif
                    if (listener.dns_) {
#if XOS_SERVICE_DNS
                    ProcessDns(client, listener.dns_);
#endif
                } else {
#if XOS_SERVICE_HTTP || XOS_SERVICE_WEBSOCKET
                    ProcessWeb(id, client, listener);
#endif
                }
                client.closing_ = client.closing_ || peerClosed;
            }
        }
        const auto error = Advance(id, client);
        if (error || (client.closing_ && client.sending_ == 0 && client.output_.empty())) {
            Drop(id, true);
            if (error) {
                Report(id, error);
            }
        }
    } catch (const std::system_error& error) {
        Drop(id, true);
        Report(id, error.code());
    } catch (...) {
        Drop(id, true);
        Report(id, std::make_error_code(std::errc::operation_canceled));
    }
}

#if XOS_SERVICE_HTTP || XOS_SERVICE_WEBSOCKET
/**
 * @brief Advance HTTP or dispatch WebSocket frames once the stream upgrades.
 * @param id Socket identity.
 * @param client HTTP or WebSocket session.
 * @param listener Owning application handlers.
 */
void EventLoop::Impl::ProcessWeb(
    std::uintptr_t id, Detail::Connection& client, const Detail::Listener& listener) {
    if (!client.upgraded_) {
        ProcessHttp(id, client, listener);
    }
#if XOS_SERVICE_WEBSOCKET
    if (client.upgraded_ && !client.closing_) {
        ProcessWebSocket(id, client, listener.websocket_);
    }
#endif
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
#if XOS_SERVICE_WEBSOCKET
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
        } else
#endif
            if (listener.http_) {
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
    bool keepAlive = response.keep_alive_ && request.version_ == "HTTP/1.1" &&
                     request.method_ != "CONNECT" && !Detail::HasToken(request, "connection", "close");
    const bool head = request.method_ == "HEAD";
    auto wire = Detail::SerializeHttp(response, head, request.version_, keepAlive);
    if (wire.size() > Available(client)) {
        response         = {};
        response.status_ = 500;
        keepAlive        = false;
        wire             = Detail::SerializeHttp(response, head, request.version_);
    }
    client.output_.append(wire);
    client.closing_ = !keepAlive;
    if (client.closing_) {
        client.input_ = {};
    }
    client.http_ = {};
}
#endif

#if XOS_SERVICE_WEBSOCKET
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
                payload = {static_cast<char>(frame >> 8U), static_cast<char>(frame & 255U)};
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
#endif

#if XOS_SERVICE_DNS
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
#endif

/**
 * @brief Send the initial greeting only after the relevant transport becomes ready.
 * @param client Accepted stream.
 * @param listener Server selecting SMTP, POP3, or IMAP.
 */
void EventLoop::Impl::Greet(Detail::Connection& client, const Detail::Listener& listener) {
    if (client.mail_ready_ || (client.tls_ && !client.tls_->IsReady())) {
        return;
    }
    if (listener.mail_) {
        client.output_.append("220 localhost ESMTP ready\r\n");
        client.mail_ready_ = true;
    } else if (listener.mailbox_) {
        client.output_.append(
            listener.imap_ ? "* OK IMAP mailbox ready\r\n" : "+OK POP3 mailbox ready\r\n");
        client.mail_ready_ = true;
    }
}

#if XOS_SERVICE_MQTT
/**
 * @brief Queue one broker publication for each matching clean session.
 * @param listener Listener identity scoping the broker.
 * @param topic Publication topic.
 * @param bytes Publication payload.
 */
void EventLoop::Impl::Publish(
    std::uintptr_t   listener,
    std::string_view topic,
    std::string_view bytes) {
    std::string wire;
    for (auto& [id, client] : clients_) {
        if (client.listener_ != listener || client.closing_ || !client.mqtt_.connected_ ||
            !std::ranges::any_of(client.mqtt_.filters_, [&](const auto& filter) {
                return Detail::MatchesMqtt(filter, topic);
            })) {
            continue;
        }
        if (wire.empty()) {
            wire = Detail::EncodeMqtt(topic, bytes);
        }
        if (wire.size() <= Available(client)) {
            if (!client.deferred_write_) {
                deferred_writes_.push_back(id);
                client.deferred_write_ = true;
            }
            client.output_.append(wire);
        }
    }
}
#endif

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
        try {
            listeners_.at(listener).websocket_(id, WebSocketEvent::CLOSE, {});
        } catch (const std::system_error& error) {
            Report(id, error.code());
        } catch (...) {
            Report(id, std::make_error_code(std::errc::operation_canceled));
        }
    }
}

/**
 * @brief Replace the runtime observer between dispatch batches.
 * @param handler Application observer.
 * @return Empty on success or device_or_resource_busy in a callback.
 */
std::error_code EventLoop::Impl::SetErrorHandler(const ErrorHandler& handler) {
    if (dispatching_) {
        return std::make_error_code(std::errc::device_or_resource_busy);
    }
    error_handler_ = handler;
    return {};
}

/**
 * @brief Deliver a runtime error without allowing observer failure to stop unrelated work.
 * @param id Listener or stream identity.
 * @param error Original problem.
 */
void EventLoop::Impl::Report(std::uintptr_t id, std::error_code error) noexcept {
    if (error_handler_) {
        try {
            error_handler_(id, error);
        } catch (...) {
            // The observer must not disrupt the operation recovering from the original error.
        }
    }
}

/**
 * @brief Retry failed listener submissions after a short delay.
 * @param id Socket to rearm.
 * @param deferredError Error from the previous accept or UDP receive, when applicable.
 */
void EventLoop::Impl::Rearm(std::uintptr_t id, std::error_code deferredError) {
    const auto error = deferredError ? deferredError : backend_->Read(id);
    if (error) {
        rearm_.insert_or_assign(id, Clock::now() + kSweepInterval);
        const auto datagram = datagrams_.find(id);
        Report(datagram == datagrams_.end() ? id : datagram->second, error);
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
