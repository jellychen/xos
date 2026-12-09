/**
 * @file client.cc
 * @brief Exposes synchronous and asynchronous WebSocket operations.
 */

#include "client.h"
#include "event-loop.h"
#include "session.h"

namespace Net {

/**
 * @brief Create a WebSocket client with the supplied operation limits.
 * @param options TLS settings, operation timeouts and frame and queue limits.
 * @throws std::invalid_argument If a timeout or capacity is outside its supported range.
 */
WebSocketClient::WebSocketClient(WebSocketOptions options) : options_(std::move(options)) {
    for (const auto timeout :
         {options_.connect_timeout_,
          options_.handshake_timeout_,
          options_.send_timeout_,
          options_.receive_timeout_,
          options_.ping_timeout_,
          options_.close_timeout_,
          options_.message_timeout_}) {
        Detail::TimeoutMilliseconds(timeout);
    }
    if (options_.max_message_size_ == 0) {
        throw std::invalid_argument("WebSocket maximum message size must be positive");
    }
    if (options_.max_pending_operations_ == 0 || options_.max_pending_bytes_ == 0) {
        throw std::invalid_argument("WebSocket pending operation and byte limits must be positive");
    }
    options_.ca_file_ = Detail::ResolveTrustFile(std::move(options_.ca_file_));
}

/**
 * @brief Cancel the sessions and wait for active callbacks owned by this client.
 */
WebSocketClient::~WebSocketClient() {
    std::vector<std::shared_ptr<Detail::WebSocketEventLoop>> workers;
    std::shared_ptr<Detail::WebSocketEventLoop>              current;
    {
        std::lock_guard lock(mutex_);
        workers.swap(retired_);
        current = std::move(event_loop_);
    }
    if (current) {
        current->Shutdown();
    }
    for (const auto& worker : workers) {
        worker->Shutdown();
    }
}

/**
 * @brief Connect to an absolute ws:// or wss:// URL and complete the upgrade.
 * @param url Absolute ws:// or wss:// endpoint.
 * @throws Error If the transport fails or Disconnect cancels the handshake.
 * @throws std::logic_error If another connection is open or connecting.
 * @throws std::invalid_argument If the endpoint contains a null byte.
 */
void WebSocketClient::Connect(std::string_view url) {
    const Net::StopSource stop;
    {
        std::lock_guard lock(mutex_);
        if (connect_stop_.stop_possible() || (session_ && session_->IsOpen()) ||
            (event_loop_ && event_loop_->IsActive())) {
            throw std::logic_error("WebSocket client has an active connection or upgrade");
        }
        RetireEventLoop();
        connect_stop_ = stop;
    }

    std::shared_ptr<Detail::WebSocketSession> session;
    std::exception_ptr                       failure;
    try {
        session = std::make_shared<Detail::WebSocketSession>(
            url, options_, nullptr, stop.get_token());
    } catch (...) {
        failure = std::current_exception();
    }

    std::lock_guard lock(mutex_);
    if (connect_stop_ != stop) {
        throw Error(ErrorKind::CANCELLED, "WebSocket handshake cancelled");
    }
    connect_stop_ = Net::StopSource(Net::NoStopState);
    if (failure) {
        std::rethrow_exception(failure);
    }
    session_ = std::move(session);
}

/**
 * @brief Check whether the session currently accepts WebSocket traffic.
 * @return True while the connection is open for application traffic.
 */
bool WebSocketClient::IsOpen() const {
    std::lock_guard lock(mutex_);
    return event_loop_ ? event_loop_->IsOpen() : session_ && session_->IsOpen();
}

/**
 * @brief Start a connection on a background worker and subscribe to its events.
 * @param url Absolute ws:// or wss:// URL.
 * @param events Optional connection, message, error and close callbacks.
 * @return A future completed when the handshake succeeds or fails.
 * @throws std::logic_error If a connection is already active.
 * @throws Error If active callbacks from previous connections fill the reconnect backlog.
 */
std::future<void> WebSocketClient::ConnectAsync(std::string_view url, WebSocketEvents events) {
    return Detail::SubmitFuture<void>([&](auto completion) {
        StartConnect(url, std::move(events), std::move(completion));
    });
}

/**
 * @brief Start one connection for either completion style.
 */
void WebSocketClient::StartConnect(
    std::string_view url, WebSocketEvents events, Detail::Completion<void> completion) {
    std::lock_guard lock(mutex_);
    if (connect_stop_.stop_possible() || (session_ && session_->IsOpen()) ||
        (event_loop_ && event_loop_->IsActive())) {
        throw std::logic_error("WebSocket client has an active connection or upgrade");
    }
    RetireEventLoop();
    session_.reset();
    auto loop   = std::make_shared<Detail::WebSocketEventLoop>(options_);
    loop->Start(url, std::move(events), std::move(completion));
    event_loop_ = std::move(loop);
}

/**
 * @brief Queue a complete UTF-8 text message.
 * @param text UTF-8 text to copy into the outgoing operation.
 * @return Future for sending the complete text frame.
 */
std::future<void> WebSocketClient::SendTextAsync(std::string_view text) {
    return Detail::SubmitFuture<void>([&](auto completion) {
        GetEventLoop()->Send(text, CURLWS_TEXT, std::move(completion));
    });
}

/**
 * @brief Queue a complete binary message.
 * @param bytes Binary bytes, including embedded NUL bytes.
 * @return Future for sending the complete binary frame.
 */
std::future<void> WebSocketClient::SendBinaryAsync(std::string_view bytes) {
    return Detail::SubmitFuture<void>([&](auto completion) {
        GetEventLoop()->Send(bytes, CURLWS_BINARY, std::move(completion));
    });
}

/**
 * @brief Queue a ping and await the matching pong.
 * @param payload Up to 125 bytes copied into the queued ping frame.
 * @return Future resolved by a matching pong or an operation failure.
 */
std::future<void> WebSocketClient::PingAsync(std::string_view payload) {
    return Detail::SubmitFuture<void>([&](auto completion) {
        GetEventLoop()->Ping(payload, std::move(completion));
    });
}

/**
 * @brief Initiate the asynchronous closing handshake.
 * @param code WebSocket wire close status.
 * @param reason Optional UTF-8 close reason.
 * @return Future resolved by peer confirmation or an operation failure.
 */
std::future<void> WebSocketClient::CloseAsync(std::uint16_t code, std::string_view reason) {
    return Detail::SubmitFuture<void>([&](auto completion) {
        GetEventLoop()->Close(code, reason, std::move(completion));
    });
}

/**
 * @brief Send a UTF-8 text message.
 * @param text UTF-8 bytes borrowed until the send returns.
 */
void WebSocketClient::SendText(std::string_view text) {
    GetSession()->Send(text, CURLWS_TEXT);
}

/**
 * @brief Send an exact sequence of bytes, including any embedded NUL bytes.
 * @param bytes Binary bytes, including embedded NUL bytes.
 */
void WebSocketClient::SendBinary(std::string_view bytes) {
    GetSession()->Send(bytes, CURLWS_BINARY);
}

/**
 * @brief Read a complete message using the default receive timeout.
 * @return Owning message containing bytes or a peer close notification.
 */
WebSocketMessage WebSocketClient::Receive() {
    return Receive(options_.receive_timeout_);
}

/**
 * @brief Read a message with a per-call deadline. A timeout leaves the connection open.
 * @param timeout Operation time budget in milliseconds.
 * @return Owning message containing bytes or a peer close notification.
 */
WebSocketMessage WebSocketClient::Receive(std::chrono::milliseconds timeout) {
    std::shared_ptr<Detail::WebSocketEventLoop> loop;
    std::shared_ptr<Detail::WebSocketSession> session;
    {
        std::lock_guard lock(mutex_);
        loop = event_loop_;
        session = session_;
    }
    if (loop) {
        return Detail::SubmitFuture<WebSocketMessage>([&](auto completion) {
            loop->Receive(timeout, std::move(completion));
        }).get();
    }
    if (!session) {
        throw Error(ErrorKind::TRANSPORT, "WebSocket client is disconnected");
    }
    return session->Receive(timeout);
}

std::future<WebSocketMessage> WebSocketClient::ReceiveAsync() {
    return ReceiveAsync(options_.receive_timeout_);
}

std::future<WebSocketMessage> WebSocketClient::ReceiveAsync(std::chrono::milliseconds timeout) {
    return Detail::SubmitFuture<WebSocketMessage>([&](auto completion) {
        GetEventLoop()->Receive(timeout, std::move(completion));
    });
}

/**
 * @brief Send a ping and wait for the matching pong.
 * @param payload Optional control payload of at most 125 bytes.
 */
void WebSocketClient::Ping(std::string_view payload) {
    GetSession()->Ping(payload);
}

/**
 * @brief Send a close frame and wait for the peer's reply within the close deadline.
 * @param code WebSocket close status.
 * @param reason Optional UTF-8 close reason of at most 123 bytes.
 * @throws std::logic_error If this is an event-driven connection.
 * @throws std::invalid_argument If the reason or status violates the close-frame rules.
 * @throws Error If sending or waiting for the reply fails or times out.
 */
void WebSocketClient::Close(std::uint16_t code, std::string_view reason) {
    std::shared_ptr<Detail::WebSocketSession> session;
    {
        std::lock_guard lock(mutex_);
        if (event_loop_) {
            throw std::logic_error("Use CloseAsync for an event-driven WebSocket connection");
        }
        session = session_;
    }
    if (session) {
        static_cast<void>(session->Close(code, reason));
    }
}

/**
 * @brief Drop the connection or cancel a pending handshake, waking any operations.
 */
void WebSocketClient::Disconnect() {
    std::shared_ptr<Detail::WebSocketSession> session;
    Net::StopSource                          opening(Net::NoStopState);
    {
        std::lock_guard lock(mutex_);
        session = std::exchange(session_, nullptr);
        opening = std::exchange(connect_stop_, Net::StopSource(Net::NoStopState));
        if (event_loop_) {
            // Publish cancellation before another caller can look up or replace the connection.
            event_loop_->Cancel();
        }
    }
    opening.request_stop();
    if (session) {
        session->Disconnect();
    }
}

/**
 * @brief Retain the synchronous session for an operation.
 * @return Shared lifetime handle for the synchronous transport.
 * @throws Error If there is no synchronous session.
 * @throws std::logic_error If the client is in event mode.
 */
std::shared_ptr<Detail::WebSocketSession> WebSocketClient::GetSession() const {
    std::lock_guard lock(mutex_);
    if (event_loop_) {
        throw std::logic_error(
            "Use asynchronous operations for an event-driven WebSocket connection");
    }
    if (!session_) {
        throw Error(ErrorKind::TRANSPORT, "WebSocket client is disconnected");
    }
    return session_;
}

/**
 * @brief Retain the current asynchronous connection for submission.
 * @return Shared lifetime handle for the asynchronous connection.
 * @throws std::logic_error If the client has no asynchronous connection.
 */
std::shared_ptr<Detail::WebSocketEventLoop> WebSocketClient::GetEventLoop() const {
    std::lock_guard lock(mutex_);
    if (!event_loop_) {
        throw std::logic_error("Call ConnectAsync before submitting WebSocket operations");
    }
    return event_loop_;
}

/**
 * @brief Prune finished connections and retain only callbacks still in progress.
 * @throws Error If previous callbacks have reached the reconnect backlog limit.
 */
void WebSocketClient::RetireEventLoop() {
    std::erase_if(retired_, [](const auto& worker) { return worker->Finished(); });
    if (!event_loop_ || event_loop_->Finished()) {
        event_loop_.reset();
        return;
    }
    if (retired_.size() >= options_.max_pending_operations_) {
        throw Error(ErrorKind::BACKPRESSURE, "Previous WebSocket callbacks are still pending");
    }
    retired_.push_back(std::move(event_loop_));
}

/**
 * @brief Dispatch the asynchronous WebSocket connect result.
 */
std::future<void> WebSocketClient::ConnectWithCallback(
    std::string_view url, AsyncCallback<void> callback, WebSocketEvents events) {
    return Detail::SubmitCallback<void>(std::move(callback), [&](auto completion) {
        StartConnect(url, std::move(events), std::move(completion));
    });
}

/**
 * @brief Dispatch the asynchronous WebSocket sendtext result.
 */
std::future<void> WebSocketClient::SendTextWithCallback(
    std::string_view text, AsyncCallback<void> callback) {
    return Detail::SubmitCallback<void>(std::move(callback), [&](auto completion) {
        GetEventLoop()->Send(text, CURLWS_TEXT, std::move(completion));
    });
}

/**
 * @brief Dispatch the asynchronous WebSocket sendbinary result.
 */
std::future<void> WebSocketClient::SendBinaryWithCallback(
    std::string_view bytes, AsyncCallback<void> callback) {
    return Detail::SubmitCallback<void>(std::move(callback), [&](auto completion) {
        GetEventLoop()->Send(bytes, CURLWS_BINARY, std::move(completion));
    });
}

/**
 * @brief Dispatch the asynchronous WebSocket ping result.
 */
std::future<void> WebSocketClient::PingWithCallback(
    AsyncCallback<void> callback, std::string_view payload) {
    return Detail::SubmitCallback<void>(std::move(callback), [&](auto completion) {
        GetEventLoop()->Ping(payload, std::move(completion));
    });
}

/**
 * @brief Dispatch the asynchronous WebSocket close result.
 */
std::future<void> WebSocketClient::CloseWithCallback(
    AsyncCallback<void> callback, std::uint16_t code, std::string_view reason) {
    return Detail::SubmitCallback<void>(std::move(callback), [&](auto completion) {
        GetEventLoop()->Close(code, reason, std::move(completion));
    });
}

/**
 * @brief Dispatch the asynchronous WebSocket receive result.
 */
std::future<void> WebSocketClient::ReceiveWithCallback(
    AsyncCallback<WebSocketMessage> callback, std::optional<std::chrono::milliseconds> timeout) {
    return Detail::SubmitCallback<WebSocketMessage>(std::move(callback), [&](auto completion) {
        GetEventLoop()->Receive(timeout.value_or(options_.receive_timeout_), std::move(completion));
    });
}

}  // namespace Net
