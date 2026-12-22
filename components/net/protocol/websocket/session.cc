/**
 * @file session.cc
 * @brief Drives the WebSocket upgrade, frame assembly and timed socket I/O.
 */

#ifdef _WIN32
#include <winsock2.h>
#endif

#include "session.h"
#include "core/error.h"
#include "protocol/http/curl-headers.h"
#include "common/strings/ascii.h"

#include <algorithm>
#include <array>
#include <climits>

namespace Net::Detail {
namespace {

using Clock = std::chrono::steady_clock;

/**
 * @brief Combined data payload limit for message assembly and synchronous receive queues.
 */
constinit PayloadBudget websocketReceiveBudget{64 * 1024 * 1024};

/**
 * @brief Validate Unicode scalar encoding before sending or exposing text.
 * @param text Candidate UTF-8 bytes.
 * @return True if the complete sequence is valid UTF-8.
 */
bool ValidUtf8(std::string_view text) {
    for (std::size_t i = 0; i < text.size();) {
        const auto first = static_cast<unsigned char>(text[i++]);
        if (first <= 0x7f) {
            continue;
        }
        const int extra = first < 0xe0 ? 1 : first < 0xf0 ? 2 : 3;
        if (first < 0xc2 || first > 0xf4 || text.size() - i < static_cast<std::size_t>(extra)) {
            return false;
        }
        const auto next = static_cast<unsigned char>(text[i]);
        if ((first == 0xe0 && next < 0xa0) || (first == 0xed && next >= 0xa0) ||
            (first == 0xf0 && next < 0x90) || (first == 0xf4 && next >= 0x90)) {
            return false;
        }
        for (int remaining = extra; remaining > 0; --remaining) {
            if ((static_cast<unsigned char>(text[i++]) & 0xc0) != 0x80) {
                return false;
            }
        }
    }
    return true;
}

/**
 * @brief Check whether a status may appear in a WebSocket close frame.
 * @param code Wire close status.
 * @return True for a permitted code.
 */
bool ValidCloseCode(std::uint16_t code) {
    return (code >= 1000 && code <= 1014 && code != 1004 && code != 1005 && code != 1006) ||
           (code >= 3000 && code <= 4999);
}

/**
 * @brief Acquire the transport lock within an operation's time budget.
 * @param mutex Lock shared by operations on the same side of the transport.
 * @param deadline Absolute steady-clock deadline.
 * @return Owning lock that releases the mutex on scope exit.
 * @throws Error If the lock could not be taken before the deadline.
 */
std::unique_lock<std::timed_mutex> LockUntil(std::timed_mutex& mutex, Clock::time_point deadline) {
    std::unique_lock lock(mutex, std::defer_lock);
    if (!lock.try_lock_until(deadline)) {
        CheckCurl(CURLE_OPERATION_TIMEDOUT, "WebSocket operation timed out");
    }
    return lock;
}

/**
 * @brief Reject work after its time budget expires.
 * @param deadline Absolute steady-clock deadline.
 * @throws Error If the operation has timed out.
 */
void CheckDeadline(Clock::time_point deadline) {
    if (Clock::now() >= deadline) {
        CheckCurl(CURLE_OPERATION_TIMEDOUT, "WebSocket operation timed out");
    }
}

/**
 * @brief Convert an absolute deadline to a clamped poll timeout.
 * @param deadline Absolute steady-clock deadline.
 * @return Milliseconds to wait, or zero if already due.
 */
int PollTimeout(Clock::time_point deadline) {
    const auto remaining = std::chrono::ceil<std::chrono::milliseconds>(deadline - Clock::now());
    return static_cast<int>(std::clamp<long long>(remaining.count(), 0, INT_MAX));
}

}  // namespace

/**
 * @brief Configure a socket transport and begin or finish its upgrade.
 * @param url Absolute ws:// or wss:// endpoint.
 * @param options Headers, TLS settings, deadlines and receive limits for this connection.
 * @param reactor Shared Multi handle for an asynchronous upgrade, or null for a blocking one.
 * @param stop Cancellation signal for a blocking upgrade.
 * @throws std::invalid_argument If the URL, headers or handshake timeouts are invalid.
 * @throws Error If transport setup or a blocking handshake fails.
 */
WebSocketSession::WebSocketSession(
    std::string_view        url,
    const WebSocketOptions& options,
    std::shared_ptr<CURLM>  reactor,
    Net::StopToken        stop)
    : options_(options), incoming_reservation_(websocketReceiveBudget) {
    RequireAsyncDns();
    if (url.find('\0') != std::string_view::npos) {
        throw std::invalid_argument("WebSocket URL contains a null byte");
    }
    /*
     * Check the selected scheme before opening the transport. External SDKs can
     * provide plain WebSocket without the TLS variant.
     */
    const auto scheme = url.substr(0, url.find(':'));
    RequireProtocol(XOS::Common::EqualsIgnoreAsciiCase(scheme, "wss") ? "wss" : "ws");
    const bool asynchronous = static_cast<bool>(reactor);
    if (!asynchronous) {
        read_poll_.reset(curl_multi_init());
        write_poll_.reset(curl_multi_init());
        reactor = std::shared_ptr<CURLM>(curl_multi_init(), curl_multi_cleanup);
        if (!read_poll_ || !write_poll_ || !reactor) {
            CheckCurl(CURLE_FAILED_INIT);
        }
    }

    auto              handle = CreateEasyHandle();
    const std::string target(url);
    SetOption(handle.get(), CURLOPT_URL, target.c_str());
    SetOption(handle.get(), CURLOPT_PROTOCOLS_STR, "ws,wss");
    ConfigureTls(handle.get(), options_.ca_file_);
    SetOption(handle.get(), CURLOPT_ERRORBUFFER, upgrade_error_.data());
    SetOption(handle.get(), CURLOPT_CONNECT_ONLY, 2L);
    SetOption(handle.get(), CURLOPT_WS_OPTIONS, static_cast<long>(CURLWS_NOAUTOPONG));
    SetOption(handle.get(), CURLOPT_NOSIGNAL, 1L);
    SetOption(handle.get(), CURLOPT_TCP_KEEPALIVE, 1L);
    SetOption(
        handle.get(), CURLOPT_CONNECTTIMEOUT_MS, TimeoutMilliseconds(options_.connect_timeout_));
    SetOption(handle.get(), CURLOPT_TIMEOUT_MS, TimeoutMilliseconds(options_.handshake_timeout_));
    SetOption(handle.get(), CURLOPT_HEADEROPT, CURLHEADER_SEPARATE);
    SetOption(
        handle.get(),
        CURLOPT_WRITEFUNCTION,
        +[](char*, std::size_t size, std::size_t count, void*) { return size * count; });
    for (const auto& [name, value] : options_.headers_) {
        AppendHeader(headers_, name, value);
    }
    if (headers_) {
        SetOption(handle.get(), CURLOPT_HTTPHEADER, headers_.get());
    }

    // libcurl keeps CONNECT_ONLY connections usable while the easy handle stays attached.
    upgrade_ = std::shared_ptr<CURL>(handle.release(), [reactor](CURL* easy) {
        curl_multi_remove_handle(reactor.get(), easy);
        curl_easy_cleanup(easy);
    });
    CheckMulti(curl_multi_add_handle(reactor.get(), upgrade_.get()));
    if (asynchronous) {
        return;
    }
    const auto notify = [poll = reactor.get()]() noexcept {
        curl_multi_wakeup(poll);
    };
    const Net::StopCallback<decltype(notify)> wake(stop, notify);
    const auto deadline = Deadline(options_.handshake_timeout_);
    for (;;) {
        if (stop.stop_requested()) {
            throw Error(ErrorKind::CANCELLED, "WebSocket handshake cancelled");
        }
        CheckDeadline(deadline);
        int running = 0;
        CheckMulti(curl_multi_perform(reactor.get(), &running));
        int remaining = 0;
        while (auto* message = curl_multi_info_read(reactor.get(), &remaining)) {
            if (message->msg == CURLMSG_DONE) {
                CheckDeadline(deadline);
                CompleteUpgrade(message->data.result);
                return;
            }
        }
        CheckMulti(curl_multi_poll(reactor.get(), nullptr, 0, PollTimeout(deadline), nullptr));
    }
}

/**
 * @brief Borrow the easy handle while the upgrade is pending.
 * @return Borrowed upgrade handle, or null after the upgrade finishes.
 */
CURL* WebSocketSession::UpgradeHandle() const noexcept {
    return upgrade_.get();
}

/**
 * @brief Validate the 101 response and publish the active connection.
 * @param result Final libcurl result code.
 * @throws Error If the upgrade fails, the status is unexpected or the socket is unavailable.
 */
void WebSocketSession::CompleteUpgrade(CURLcode result) {
    CheckCurl(result, upgrade_error_.data());
    auto connection = std::move(upgrade_);
    SetOption(connection.get(), CURLOPT_ERRORBUFFER, static_cast<char*>(nullptr));
    long status = 0;
    CheckCurl(curl_easy_getinfo(connection.get(), CURLINFO_RESPONSE_CODE, &status));
    if (status != 101) {
        throw Error(
            ErrorKind::TRANSPORT, "WebSocket upgrade returned HTTP " + std::to_string(status));
    }
    CheckCurl(curl_easy_getinfo(connection.get(), CURLINFO_ACTIVESOCKET, &socket_));
    if (socket_ == CURL_SOCKET_BAD) {
        CheckCurl(CURLE_COULDNT_CONNECT);
    }
    std::atomic_store(&handle_, std::move(connection));
}

/**
 * @brief Check whether the session currently accepts WebSocket traffic.
 * @return True while the connection is open for application traffic.
 */
bool WebSocketSession::IsOpen() const noexcept {
    return !closing_.load() && std::atomic_load(&handle_) != nullptr;
}

/**
 * @brief Validate and write a complete frame with the configured send deadline.
 * @param payload Frame payload bytes; asynchronous calls copy them before returning.
 * @param flags libcurl WebSocket frame type flags.
 */
void WebSocketSession::Send(std::string_view payload, unsigned int flags) {
    const auto deadline = Deadline(options_.send_timeout_);
    ValidateSend(payload, flags, options_.max_message_size_);
    try {
        SendFrame(payload, flags, deadline, false);
    } catch (...) {
        if (!std::atomic_load(&handle_)) {
            Disconnect();
        }
        throw;
    }
}

/**
 * @brief Check payload encoding and the size limit for the requested frame.
 * @param payload Frame payload bytes; asynchronous calls copy them before returning.
 * @param flags libcurl WebSocket frame type flags.
 * @param maxSize Maximum accepted message size in bytes.
 * @throws std::exception If the payload is oversized or invalid for its frame type.
 */
void WebSocketSession::ValidateSend(
    std::string_view payload,
    unsigned int     flags,
    std::size_t      maxSize) {
    if (flags == CURLWS_PING) {
        if (payload.size() > 125) {
            throw std::invalid_argument("WebSocket ping payload exceeds 125 bytes");
        }
        return;
    }
    if (payload.size() > maxSize) {
        throw std::length_error("WebSocket message exceeds the configured size limit");
    }
    if (flags == CURLWS_TEXT && !ValidUtf8(payload)) {
        throw std::invalid_argument("WebSocket text must be valid UTF-8");
    }
}

/**
 * @brief Encode a validated status and close reason for the wire.
 * @param code WebSocket wire close status.
 * @param reason Optional UTF-8 close reason.
 * @return Close payload in network byte order.
 * @throws std::invalid_argument If the status or reason violates WebSocket close rules.
 */
std::string WebSocketSession::EncodeClose(
    std::optional<std::uint16_t> code,
    std::string_view             reason) {
    if (!code) {
        return {};
    }
    if (!ValidCloseCode(*code) || reason.size() > 123 || !ValidUtf8(reason)) {
        throw std::invalid_argument("Invalid WebSocket close code or reason");
    }
    std::string payload;
    payload.push_back(static_cast<char>(*code >> 8));
    payload.push_back(static_cast<char>(*code & 0xff));
    payload.append(reason);
    return payload;
}

/**
 * @brief Read the next complete WebSocket event.
 * @param timeout Operation time budget in milliseconds.
 * @return Owning message containing bytes or a peer close notification.
 * @throws Error If the read or close reply fails or times out.
 */
WebSocketMessage WebSocketSession::Receive(std::chrono::milliseconds timeout) {
    const auto deadline = Deadline(timeout);
    auto       lock     = LockUntil(read_mutex_, deadline);
    static_cast<void>(Connection(false));
    if (!pending_.empty()) {
        auto message = std::move(pending_.front());
        pending_.pop_front();
        pending_bytes_ -= message.data_.size();
        incoming_reservation_.Release(message.data_.size());
        return message;
    }
    auto message = ReadMessage(deadline, false).value();
    if (message.type_ == WebSocketMessageType::CLOSE) {
        ReplyToPeerClose(message, Deadline(options_.close_timeout_));
    }
    return message;
}

/**
 * @brief Send a ping and wait for its pong.
 * @param payload Up to 125 bytes used to match the peer's pong.
 * @throws std::invalid_argument If the payload exceeds 125 bytes.
 * @throws Error If the ping fails, the peer closes, or the receive queue exceeds its limits.
 */
void WebSocketSession::Ping(std::string_view payload) {
    ValidateSend(payload, CURLWS_PING, options_.max_message_size_);
    const auto deadline = Deadline(options_.ping_timeout_);
    auto       lock     = LockUntil(read_mutex_, deadline);
    try {
        SendFrame(payload, CURLWS_PING, deadline, false);
        for (;;) {
            auto message = ReadMessage(deadline, false).value();
            if (message.type_ == WebSocketMessageType::PONG && message.data_ == payload) {
                return;
            }
            if (message.type_ == WebSocketMessageType::CLOSE) {
                ReplyToPeerClose(message, deadline);
                throw Error(ErrorKind::TRANSPORT, "WebSocket peer closed while waiting for pong");
            }
            const auto bytes = message.data_.size();
            if (pending_.size() >= 64 || bytes > options_.max_message_size_ - pending_bytes_) {
                DropTransport();
                throw Error(ErrorKind::TRANSPORT, "WebSocket pending message limit exceeded");
            }
            if (!incoming_reservation_.TryAdd(bytes)) {
                DropTransport();
                throw Error(ErrorKind::BACKPRESSURE, "WebSocket receive payload budget is full");
            }
            pending_.push_back(std::move(message));
            pending_bytes_ += bytes;
        }
    } catch (const Error&) {
        if (!std::atomic_load(&handle_)) {
            DiscardIncoming();
        }
        throw;
    } catch (...) {
        DropTransport();
        DiscardIncoming();
        throw;
    }
}

/**
 * @brief Send a close frame and wait for the peer's confirmation.
 * @param code WebSocket wire close status.
 * @param reason Optional UTF-8 close reason.
 * @return Peer close notification, or an empty close notification when already closing or closed.
 * @throws std::invalid_argument If the status or reason violates the close-frame rules.
 * @throws Error If the close handshake fails or times out.
 */
WebSocketMessage WebSocketSession::Close(std::uint16_t code, std::string_view reason) {
    const auto payload = EncodeClose(code, reason);
    if (!std::atomic_load(&handle_) || closing_.exchange(true)) {
        return {WebSocketMessageType::CLOSE, {}, std::nullopt};
    }
    curl_multi_wakeup(read_poll_.get());
    try {
        const auto deadline = Deadline(options_.close_timeout_);
        auto       lock     = LockUntil(read_mutex_, deadline);
        SendFrame(payload, CURLWS_CLOSE, deadline, true);
        WebSocketMessage message;
        do {
            message = ReadMessage(deadline, true).value();
        } while (message.type_ != WebSocketMessageType::CLOSE);
        DropTransport();
        DiscardIncoming();
        return message;
    } catch (...) {
        Disconnect();
        throw;
    }
}

/**
 * @brief Read available frame data without waiting on the socket.
 * @param progress Set when a read can make further progress without waiting.
 * @param received Set if libcurl delivered any frame data during this call.
 * @param pong Set to the latest complete Ping payload that needs a reply.
 * @return Complete message, or no message if more data is needed.
 */
std::optional<WebSocketMessage> WebSocketSession::TryReceiveEvent(
    bool&                       progress,
    bool&                       received,
    std::optional<std::string>& pong) {
    received = false;
    return ReadMessage(TimePoint::max(), false, &progress, &received, &pong);
}

/**
 * @brief Expose the read deadline to the asynchronous reactor that owns the session.
 * @return Absolute assembly deadline, or the maximum time point when between messages.
 */
WebSocketSession::TimePoint WebSocketSession::MessageDeadline() const noexcept {
    return message_deadline_;
}

/**
 * @brief Advance a frame write without waiting on the socket.
 * @param payload View advanced past the bytes accepted by libcurl.
 * @param flags libcurl WebSocket frame type flags.
 * @return True after all bytes of the outgoing frame have been sent.
 */
bool WebSocketSession::TrySendEvent(std::string_view& payload, unsigned int flags) {
    return SendChunk(payload, flags, false);
}

/**
 * @brief Describe the socket and requested readiness events for polling.
 * @param interests Read and write readiness bits to watch.
 * @return Descriptor with the supplied readiness mask.
 */
curl_waitfd WebSocketSession::PollSocket(short interests) const noexcept {
    return {socket_, interests, 0};
}

/**
 * @brief Drop the transport and wake operations waiting on the connection.
 */
void WebSocketSession::Disconnect() noexcept {
    DropTransport();
    std::lock_guard lock(read_mutex_);
    DiscardIncoming();
}

/**
 * @brief Close the transport and wake waiters without acquiring the reader lock.
 */
void WebSocketSession::DropTransport() noexcept {
    std::shared_ptr<CURL> dropped;
    {
        // Fence off native reads and writes before publishing the disconnect.
        std::lock_guard lock(curl_mutex_);
        dropped = std::atomic_exchange(&handle_, std::shared_ptr<CURL>{});
    }
    if (read_poll_) {
        curl_multi_wakeup(read_poll_.get());
        curl_multi_wakeup(write_poll_.get());
    }
}

/**
 * @brief Clear fragmented messages and the synchronous receive queue on the read side.
 * @pre The caller holds the reader lock or runs on the asynchronous reactor.
 */
void WebSocketSession::DiscardIncoming() noexcept {
    std::string{}.swap(partial_message_);
    std::string{}.swap(partial_control_);
    pending_.clear();
    pending_bytes_    = 0;
    message_deadline_ = TimePoint::max();
    incoming_reservation_.Reset();
}

/**
 * @brief Retain the easy handle while a socket operation is active.
 * @param allowClosing Whether the operation may continue after a close has started.
 * @return Shared lifetime handle for the live libcurl transport.
 * @throws Error If the socket is closed or a closing connection cannot be used.
 */
std::shared_ptr<CURL> WebSocketSession::Connection(bool allowClosing) const {
    auto handle = std::atomic_load(&handle_);
    if (!handle || (!allowClosing && closing_.load())) {
        throw Error(ErrorKind::TRANSPORT, "WebSocket connection is closed");
    }
    return handle;
}

/**
 * @brief Wait for requested readiness events or the deadline.
 * @param poll Multi handle used to wait for socket readiness.
 * @param events Read and write readiness bits to wait for.
 * @param deadline Absolute time on the steady clock.
 * @param allowClosing Whether the operation may continue after a close has started.
 */
void WebSocketSession::Wait(CURLM* poll, short events, TimePoint deadline, bool allowClosing) {
    // Keep the descriptor owned during polling, even if another thread disconnects.
    const auto  handle = Connection(allowClosing);
#ifdef _WIN32
    // Concurrent curl_multi_poll calls use WSAEventSelect on the same socket.
    // A writer would replace the reader's event registration and lose its wakeup.
    if (events == CURL_WAIT_POLLOUT) {
        WSAPOLLFD writer{socket_, POLLWRNORM, 0};
        // WSAPoll has no curl_multi_wakeup. Bound the wait so disconnect stays responsive.
        if (WSAPoll(&writer, 1, std::min(PollTimeout(deadline), 25)) == SOCKET_ERROR) {
            throw Error(ErrorKind::TRANSPORT, "WebSocket write poll failed",
                        std::error_code(WSAGetLastError(), std::system_category()));
        }
        return;
    }
#endif
    curl_waitfd descriptor{socket_, events, 0};
    CheckMulti(curl_multi_poll(poll, &descriptor, 1, PollTimeout(deadline), nullptr));
}

/**
 * @brief Write available bytes and advance the remaining payload view.
 * @param payload Frame payload bytes; asynchronous calls copy them before returning.
 * @param flags libcurl WebSocket frame type flags.
 * @param allowClosing Whether the frame can also be written while closing.
 * @return True when the current frame has been fully written.
 */
bool WebSocketSession::SendChunk(
    std::string_view& payload, unsigned int flags, bool allowClosing) {
    std::size_t sent = 0;
    CURLcode    result;
    {
        std::lock_guard curlLock(curl_mutex_);
        const auto     handle = Connection(allowClosing);
        result = curl_ws_send(handle.get(), payload.data(), payload.size(), &sent, 0, flags);
    }
    payload.remove_prefix(sent);
    if (result != CURLE_AGAIN) {
        CheckCurl(result);
    }
    return result == CURLE_OK && payload.empty();
}

/**
 * @brief Write a complete frame before its deadline.
 * @param payload Frame payload bytes; asynchronous calls copy them before returning.
 * @param flags libcurl WebSocket frame type flags.
 * @param deadline Absolute time on the steady clock.
 * @param allowClosing Whether the operation may continue after a close has started.
 */
void WebSocketSession::SendFrame(
    std::string_view payload,
    unsigned int     flags,
    TimePoint        deadline,
    bool             allowClosing) {
    auto lock = LockUntil(write_mutex_, deadline);
    static_cast<void>(Connection(allowClosing));
    CheckDeadline(deadline);
    try {
        // Once admitted, the frame can finish ahead of a concurrent graceful close.
        while (!SendChunk(payload, flags, true)) {
            Wait(write_poll_.get(), CURL_WAIT_POLLOUT, deadline, true);
            CheckDeadline(deadline);
        }
    } catch (...) {
        // The peer may have received the start of a frame, so the stream cannot be reused.
        DropTransport();
        throw;
    }
}

/**
 * @brief Reply to a peer close and release the transport even if the reply fails.
 * @param message Peer close code and reason to use in the reply.
 * @param deadline Absolute deadline for sending the reply.
 * @pre The caller holds the reader lock.
 * @throws Error If the reply cannot be sent before its deadline or the transport fails.
 */
void WebSocketSession::ReplyToPeerClose(const WebSocketMessage& message, TimePoint deadline) {
    try {
        SendFrame(EncodeClose(message.close_code_, message.data_), CURLWS_CLOSE, deadline, false);
    } catch (...) {
        // The peer has already closed, even if a blocked writer prevented the reply.
        DropTransport();
        DiscardIncoming();
        throw;
    }
    DropTransport();
    DiscardIncoming();
}

/**
 * @brief Reassemble frames and optionally wait for a complete message.
 * @param deadline Absolute time on the steady clock.
 * @param allowClosing Whether the operation may continue after a close has started.
 * @param progress Set when a read can make further progress without waiting.
 * @param received Optional flag set when libcurl delivers any frame data.
 * @param pong Optional storage for the latest Ping payload in nonblocking mode.
 * @return Complete message, or no message when nonblocking work must yield.
 */
std::optional<WebSocketMessage> WebSocketSession::ReadMessage(
    TimePoint                   deadline,
    bool                        allowClosing,
    bool*                       progress,
    bool*                       received,
    std::optional<std::string>* pong) {
    try {
        std::array<char, 16 * 1024> buffer;
        for (std::size_t chunks = 0; !progress || chunks < 16; ++chunks) {
            const auto now = Clock::now();
            if (now >= message_deadline_) {
                DropTransport();
                DiscardIncoming();
                CheckCurl(CURLE_OPERATION_TIMEDOUT, "WebSocket message assembly timed out");
            }
            if (now >= deadline) {
                CheckCurl(CURLE_OPERATION_TIMEDOUT, "WebSocket operation timed out");
            }
            std::size_t   count = 0;
            curl_ws_frame frame{};
            CURLcode      result;
            {
                std::lock_guard      curlLock(curl_mutex_);
                const auto           handle   = Connection(allowClosing);
                const curl_ws_frame* metadata = nullptr;
                result =
                    curl_ws_recv(handle.get(), buffer.data(), buffer.size(), &count, &metadata);
                if (metadata) {
                    frame = *metadata;
                }
            }
            if (result == CURLE_AGAIN) {
                if (progress) {
                    *progress = false;
                    return std::nullopt;
                }
                Wait(
                    read_poll_.get(),
                    CURL_WAIT_POLLIN,
                    std::min(deadline, message_deadline_),
                    allowClosing);
                continue;
            }
            CheckCurl(result);
            if (frame.flags == 0) {
                throw Error(ErrorKind::TRANSPORT, "WebSocket receive returned no frame");
            }
            if (progress) {
                *progress = true;
            }
            if (received) {
                *received = true;
            }
            const bool control    = (frame.flags & (CURLWS_CLOSE | CURLWS_PING | CURLWS_PONG)) != 0;
            const bool incomplete = frame.bytesleft != 0 || (frame.flags & CURLWS_CONT);
            auto&      data       = control ? partial_control_ : partial_message_;
            const auto limit      = control ? std::size_t{125} : options_.max_message_size_;
            if (count > limit - data.size() ||
                static_cast<std::uintmax_t>(frame.bytesleft) > limit - data.size() - count) {
                throw Error(
                    ErrorKind::TRANSPORT, "WebSocket frame exceeds the configured size limit");
            }
            if (!control) {
                if (!incoming_reservation_.TryAdd(count)) {
                    throw Error(
                        ErrorKind::BACKPRESSURE, "WebSocket receive payload budget is full");
                }
                if (incomplete && message_deadline_ == TimePoint::max()) {
                    message_deadline_ = Deadline(options_.message_timeout_);
                }
            }
            data.append(buffer.data(), count);
            if (incomplete) {
                continue;
            }
            auto complete = std::exchange(data, {});
            if (!control) {
                incoming_reservation_.Release(complete.size());
                message_deadline_ = TimePoint::max();
            }
            if (frame.flags & CURLWS_CLOSE) {
                if (complete.empty()) {
                    return WebSocketMessage{WebSocketMessageType::CLOSE, {}, std::nullopt};
                }
                if (complete.size() < 2) {
                    throw Error(ErrorKind::TRANSPORT, "Invalid WebSocket close payload");
                }
                const auto code = static_cast<std::uint16_t>(
                    (static_cast<unsigned char>(complete[0]) << 8) |
                    static_cast<unsigned char>(complete[1]));
                complete.erase(0, 2);
                if (!ValidCloseCode(code) || !ValidUtf8(complete)) {
                    throw Error(ErrorKind::TRANSPORT, "Invalid WebSocket close payload");
                }
                return WebSocketMessage{WebSocketMessageType::CLOSE, std::move(complete), code};
            }
            if (frame.flags & CURLWS_PONG) {
                return WebSocketMessage{
                    WebSocketMessageType::PONG, std::move(complete), std::nullopt};
            }
            if (frame.flags & CURLWS_PING) {
                // Reply after the whole control frame has arrived across all socket reads.
                if (pong) {
                    *pong = std::move(complete);
                } else {
                    SendFrame(
                        complete,
                        CURLWS_PONG,
                        std::min(deadline, Deadline(options_.send_timeout_)),
                        allowClosing);
                }
                continue;
            }
            if ((frame.flags & CURLWS_TEXT) && !ValidUtf8(complete)) {
                throw Error(ErrorKind::TRANSPORT, "WebSocket peer sent invalid UTF-8");
            }
            const auto type = (frame.flags & CURLWS_BINARY) ? WebSocketMessageType::BINARY
                                                            : WebSocketMessageType::TEXT;
            return WebSocketMessage{type, std::move(complete), std::nullopt};
        }
        return std::nullopt;
    } catch (const Error& error) {
        if (error.Kind() != ErrorKind::TIMEOUT && !closing_.load()) {
            DropTransport();
            DiscardIncoming();
        }
        throw;
    } catch (...) {
        DropTransport();
        DiscardIncoming();
        throw;
    }
}

}  // namespace Net::Detail
