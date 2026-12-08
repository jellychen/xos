/**
 * @file event-loop.cc
 * @brief Sequences WebSocket commands and reports application events.
 */

#include "event-loop.h"
#include "core/callback-pool.h"
#include "reactor.h"

#include <algorithm>

namespace Net::Detail {
namespace {

using Clock = std::chrono::steady_clock;

/**
 * @brief Shared limit on application data buffered by pending and active WebSocket sends.
 */
constinit PayloadBudget websocketSendBudget{128 * 1024 * 1024};
constinit PayloadBudget websocketReadBudget{64 * 1024 * 1024};

constinit PayloadBudget websocketConnectionSlots{8192};

/**
 * @brief Create a common timeout failure for a queued operation.
 * @param message Timeout diagnostic.
 * @return Exception pointer carrying the timeout.
 */
std::exception_ptr TimeoutError(const char* message) {
    return std::make_exception_ptr(Error(ErrorKind::TIMEOUT, message, CURLE_OPERATION_TIMEDOUT));
}

/**
 * @brief Return an already-failed future for a rejected submission.
 * @param failure Original operation exception.
 * @return Future ready with the supplied exception.
 */
template <typename T = void>
std::future<T> FailedOperation(std::exception_ptr failure) {
    std::promise<T> result;
    result.set_exception(std::move(failure));
    return result.get_future();
}

}  // namespace

/**
 * @brief Create an event-driven connection with separate I/O and callback scheduling.
 * @param options Operation or session settings.
 */
WebSocketEventLoop::WebSocketEventLoop(const WebSocketOptions& options)
    : options_(options),
      reactor_(WebSocketReactor::Select()),
      message_reservation_(websocketReadBudget),
      connection_slot_(websocketConnectionSlots) {
}

/**
 * @brief Enqueue the connection and return its upgrade future.
 * @param url Absolute URL or request path accepted by this operation.
 * @param events Application handlers taken after the connection is admitted.
 * @return Future for the connection's handshake.
 */
std::future<void> WebSocketEventLoop::Start(std::string_view url, WebSocketEvents&& events) {
    has_message_handler_ = static_cast<bool>(events.on_message_);
    if (has_message_handler_ && options_.buffer_received_messages_) {
        throw std::invalid_argument("Buffered WebSocket receives require omitting on_message_");
    }
    if (!connection_slot_.TryAdd(1)) {
        terminal_ = true;
        finished_.store(true);
        return FailedOperation(std::make_exception_ptr(
            Error(ErrorKind::BACKPRESSURE, "WebSocket connection limit reached")));
    }
    url_                = url;
    handshake_deadline_ = Deadline(options_.handshake_timeout_);
    auto result         = opened_.get_future();
    events_             = std::move(events);
    try {
        reactor_.Add(shared_from_this());
    } catch (...) {
        Finish(std::current_exception());
    }
    return result;
}

/**
 * @brief Copy and queue a text or binary frame for asynchronous sending.
 * @param data Input bytes borrowed for the duration of the call.
 * @param flags libcurl WebSocket frame type flags.
 * @return Future settled when the frame is sent or fails.
 */
std::future<void> WebSocketEventLoop::Send(std::string_view data, unsigned int flags) {
    if (data.size() > options_.max_message_size_) {
        return FailedOperation(
            std::make_exception_ptr(
                std::length_error("WebSocket message exceeds the configured size limit")));
    }
    return Submit(flags, data, options_.send_timeout_);
}

std::future<WebSocketMessage> WebSocketEventLoop::Receive(std::chrono::milliseconds timeout) {
    const auto deadline = Deadline(timeout);
    std::lock_guard lock(mutex_);
    if (has_message_handler_) {
        throw std::logic_error("WebSocket Receive requires omitting on_message_");
    }
    if (terminal_ || !accepting_ || close_queued_ || cancelled_.load()) {
        return FailedOperation<WebSocketMessage>(std::make_exception_ptr(
            Error(ErrorKind::TRANSPORT, "WebSocket connection is closing")));
    }
    if (Clock::now() >= deadline) {
        return FailedOperation<WebSocketMessage>(TimeoutError("WebSocket receive timed out"));
    }
    if (!messages_.empty()) {
        std::promise<WebSocketMessage> completion;
        auto result = completion.get_future();
        const auto bytes = messages_.front().data_.size();
        completion.set_value(std::move(messages_.front()));
        messages_.pop_front();
        message_bytes_ -= bytes;
        message_reservation_.Release(bytes + sizeof(WebSocketMessage));
        return result;
    }
    if (reads_.size() >= options_.max_pending_operations_) {
        return FailedOperation<WebSocketMessage>(std::make_exception_ptr(
            Error(ErrorKind::BACKPRESSURE, "WebSocket receive queue is full")));
    }
    auto result = reads_.emplace_back(PendingRead{deadline, {}}).result.get_future();
    reactor_.Wake();
    return result;
}

void WebSocketEventLoop::DeliverRead(WebSocketMessage message) {
    std::lock_guard lock(mutex_);
    const auto now = Clock::now();
    while (!reads_.empty() && reads_.front().deadline <= now) {
        reads_.front().result.set_exception(TimeoutError("WebSocket receive timed out"));
        reads_.pop_front();
    }
    if (!reads_.empty()) {
        reads_.front().result.set_value(std::move(message));
        reads_.pop_front();
        return;
    }
    if (!options_.buffer_received_messages_) {
        return;
    }
    const auto bytes = message.data_.size();
    if (messages_.size() >= options_.max_pending_operations_ ||
        bytes > options_.max_pending_bytes_ - message_bytes_ ||
        !message_reservation_.TryAdd(bytes + sizeof(WebSocketMessage))) {
        throw Error(ErrorKind::BACKPRESSURE, "WebSocket buffered receive queue is full");
    }
    messages_.push_back(std::move(message));
    message_bytes_ += bytes;
}

/**
 * @brief Queue a ping operation whose future completes on its matching pong.
 * @param data Input bytes borrowed for the duration of the call.
 * @return Future settled when a matching pong arrives or the operation fails.
 */
std::future<void> WebSocketEventLoop::Ping(std::string_view data) {
    if (data.size() > 125) {
        return FailedOperation(
            std::make_exception_ptr(
                std::invalid_argument("WebSocket ping payload exceeds 125 bytes")));
    }
    return Submit(CURLWS_PING, data, options_.ping_timeout_);
}

/**
 * @brief Queue a close frame and return its handshake future.
 * @param code WebSocket wire close status.
 * @param reason Optional UTF-8 close reason.
 * @return Future settled after the close handshake or its deadline.
 */
std::future<void> WebSocketEventLoop::Close(std::uint16_t code, std::string_view reason) {
    try {
        return Submit(
            CURLWS_CLOSE, WebSocketSession::EncodeClose(code, reason), options_.close_timeout_);
    } catch (const std::invalid_argument&) {
        return FailedOperation(std::current_exception());
    }
}

/**
 * @brief Check whether the session currently accepts WebSocket traffic.
 * @return True while the connection is open for application traffic.
 */
bool WebSocketEventLoop::IsOpen() const {
    std::lock_guard lock(mutex_);
    return accepting_ && connected_.load() && !cancelled_.load();
}

/**
 * @brief Check whether the current connection still owns pending work.
 * @return True before cancellation or terminal completion.
 */
bool WebSocketEventLoop::IsActive() const {
    std::lock_guard lock(mutex_);
    return !terminal_ && !cancelled_.load();
}

/**
 * @brief Check whether both I/O and callback dispatch are complete.
 * @return True after I/O and application callbacks have drained.
 */
bool WebSocketEventLoop::Finished() const {
    std::lock_guard lock(callback_mutex_);
    return finished_.load() && !callback_scheduled_;
}

/**
 * @brief Request immediate termination on the reactor.
 */
void WebSocketEventLoop::Cancel() {
    cancelled_.store(true);
    reactor_.Wake();
}

/**
 * @brief Suppress queued callbacks and wait for an active handler when safe.
 */
void WebSocketEventLoop::Shutdown() {
    notify_.store(false);
    Cancel();
    std::unique_lock lock(callback_mutex_);
    callbacks_.clear();
    CallbackPool::WebSocket().ReleasePayload(callback_bytes_);
    callback_bytes_ = 0;
    if (callback_thread_ != std::this_thread::get_id()) {
        callbacks_idle_.wait(lock, [this] { return callback_thread_ == std::thread::id{}; });
    }
}

/**
 * @brief Reserve queue space and publish an outgoing operation.
 * @param flags libcurl WebSocket frame type flags.
 * @param payload Frame payload bytes; asynchronous calls copy them before returning.
 * @param timeout Operation time budget in milliseconds.
 * @return Future settled when the operation finishes or expires.
 */
std::future<void> WebSocketEventLoop::Submit(
    unsigned int              flags,
    std::string_view          payload,
    std::chrono::milliseconds timeout) {
    const auto      deadline = Deadline(timeout);
    std::lock_guard lock(mutex_);
    if (!accepting_ || terminal_ || close_queued_ || cancelled_.load()) {
        return FailedOperation(
            std::make_exception_ptr(
                Error(ErrorKind::TRANSPORT, "WebSocket connection is closing")));
    }
    if (flags != CURLWS_CLOSE && (pending_.size() >= options_.max_pending_operations_ ||
                                  payload.size() > options_.max_pending_bytes_ - pending_bytes_)) {
        return FailedOperation(
            std::make_exception_ptr(Error(
                ErrorKind::BACKPRESSURE, "WebSocket outgoing queue reached its configured limit")));
    }
    PayloadReservation reservation(websocketSendBudget);
    if (flags != CURLWS_CLOSE && !reservation.TryAdd(payload.size())) {
        return FailedOperation(
            std::make_exception_ptr(
                Error(ErrorKind::BACKPRESSURE, "WebSocket outgoing payload budget is full")));
    }
    auto& command = pending_.emplace_back(
        WebSocketOperation{flags, std::move(reservation), std::string(payload), deadline, {}});
    pending_bytes_ += payload.size();
    close_queued_ = flags == CURLWS_CLOSE;
    reactor_.Wake();
    return command.result_.get_future();
}

/**
 * @brief Fail timed-out outgoing operations and find the next deadline.
 * @return Earliest remaining queued deadline.
 */
WebSocketEventLoop::TimePoint WebSocketEventLoop::ExpirePending() {
    const auto                    now  = Clock::now();
    auto                          next = TimePoint::max();
    std::list<WebSocketOperation> expired;
    {
        std::lock_guard lock(mutex_);
        std::erase_if(reads_, [&](PendingRead& read) {
            if (read.deadline <= now) {
                read.result.set_exception(TimeoutError("WebSocket receive timed out"));
                return true;
            }
            next = std::min(next, read.deadline);
            return false;
        });
        for (auto entry = pending_.begin(); entry != pending_.end();) {
            const auto current = entry++;
            if (current->deadline_ > now) {
                next = std::min(next, current->deadline_);
            } else {
                pending_bytes_ -= current->payload_.size();
                if (current->flags_ == CURLWS_CLOSE) {
                    close_queued_ = false;
                }
                expired.splice(expired.end(), pending_, current);
            }
        }
    }
    for (auto& command : expired) {
        const auto error = TimeoutError("WebSocket operation timed out in the outgoing queue");
        command.ReleasePayload();
        command.result_.set_exception(error);
        Report(error);
    }
    return next;
}

/**
 * @brief Claim the next outgoing operation when its ordering constraints allow it.
 * @return Next operation, or an empty optional when none can be admitted.
 */
std::optional<WebSocketOperation> WebSocketEventLoop::NextWork() {
    std::lock_guard lock(mutex_);
    if (pending_.empty() || (ping_ && pending_.front().flags_ == CURLWS_PING)) {
        return std::nullopt;
    }
    auto work = std::move(pending_.front());
    pending_.pop_front();
    pending_bytes_ -= work.payload_.size();
    return work;
}

/**
 * @brief Select and validate the next frame to write.
 * @return True when an operation was rejected and work should be checked again.
 */
bool WebSocketEventLoop::BeginOutput() {
    if (output_) {
        return false;
    }
    if (peer_close_deadline_) {
        auto            reply = WebSocketSession::EncodeClose(close_.close_code_, close_.data_);
        std::lock_guard lock(mutex_);
        if (!pending_.empty() && pending_.back().flags_ == CURLWS_CLOSE) {
            // A queued local close can complete with the same reply to the peer.
            output_.emplace(std::move(pending_.back()));
            pending_.pop_back();
            pending_bytes_ -= output_->payload_.size();
            output_->payload_  = std::move(reply);
            output_->deadline_ = std::min(output_->deadline_, *peer_close_deadline_);
        } else {
            output_.emplace(
                WebSocketOperation{CURLWS_CLOSE, {}, std::move(reply), *peer_close_deadline_, {}});
        }
        return false;
    }
    if (pong_) {
        // Coalesce new Ping frames while the writer is occupied to keep control work bounded.
        output_.emplace(
            WebSocketOperation{
                CURLWS_PONG, {}, std::move(*pong_), Deadline(options_.send_timeout_), {}});
        pong_.reset();
        return false;
    }
    if (closing_) {
        return false;
    }
    auto work = NextWork();
    if (!work) {
        return false;
    }
    output_.emplace(std::move(*work));
    if (output_->flags_ == CURLWS_CLOSE) {
        return false;
    }
    try {
        WebSocketSession::ValidateSend(
            output_->payload_, output_->flags_, options_.max_message_size_);
    } catch (const std::invalid_argument&) {
        const auto failure = std::current_exception();
        output_->ReleasePayload();
        output_->result_.set_exception(failure);
        output_.reset();
        Report(failure);
        return true;
    }
    return false;
}

/**
 * @brief Continue the current frame and advance its completion state.
 * @param session Live transport for this connection.
 * @return True after the current transmission made completion progress.
 */
bool WebSocketEventLoop::AdvanceOutput(WebSocketSession& session) {
    ExpireActive(Clock::now());
    if (!output_) {
        return true;
    }
    if (output_->flags_ == CURLWS_CLOSE && !output_->started_) {
        std::lock_guard lock(mutex_);
        accepting_ = false;
    }
    output_->started_    = true;
    auto       remaining = std::string_view(output_->payload_).substr(output_->sent_);
    const bool done      = session.TrySendEvent(remaining, output_->flags_);
    output_->sent_       = output_->payload_.size() - remaining.size();
    if (!done) {
        return false;
    }
    switch (output_->flags_) {
    case CURLWS_PING: ping_.emplace(std::move(*output_)); break;
    case CURLWS_CLOSE:
        if (peer_close_deadline_) {
            CompleteClose(output_);
        } else {
            closing_.emplace(std::move(*output_));
        }
        break;
    default:
        output_->ReleasePayload();
        output_->result_.set_value();
        break;
    }
    output_.reset();
    return true;
}

/**
 * @brief Match control replies or enqueue a completed application message.
 * @param message Complete event or control message read from the peer.
 * @return True when the peer completed the close handshake.
 * @throws Error If the receive callback cannot fit in the callback queue.
 */
bool WebSocketEventLoop::ProcessMessage(WebSocketMessage message) {
    if (message.type_ == WebSocketMessageType::CLOSE) {
        close_ = std::move(message);
        if (closing_) {
            CompleteClose(closing_);
            return true;
        }
        peer_close_deadline_ = Deadline(options_.close_timeout_);
        std::lock_guard lock(mutex_);
        accepting_ = false;
    } else if (
        message.type_ == WebSocketMessageType::PONG && ping_ && message.data_ == ping_->payload_) {
        ping_->ReleasePayload();
        ping_->result_.set_value();
        ping_.reset();
    } else if (!closing_ && !has_message_handler_) {
        DeliverRead(std::move(message));
    } else if (!closing_) {
        const auto bytes = message.data_.size();
        if (!Dispatch(bytes, false, events_.on_message_, std::move(message))) {
            throw Error(
                ErrorKind::BACKPRESSURE, "WebSocket callback queue reached its configured limit");
        }
    }
    return false;
}

/**
 * @brief Resolve the close handshake and reject new work.
 * @param operation Frame operation whose close completion is being resolved.
 */
void WebSocketEventLoop::CompleteClose(std::optional<WebSocketOperation>& operation) {
    {
        std::lock_guard lock(mutex_);
        terminal_ = true;
    }
    operation->ReleasePayload();
    operation->result_.set_value();
    operation.reset();
}

/**
 * @brief Enforce deadlines for the active send, pong and close wait.
 * @param now Current steady-clock time.
 */
void WebSocketEventLoop::ExpireActive(TimePoint now) {
    if ((closing_ && now >= closing_->deadline_) ||
        (peer_close_deadline_ && now >= *peer_close_deadline_)) {
        CheckCurl(CURLE_OPERATION_TIMEDOUT, "WebSocket close timed out");
    }
    if (output_ && now >= output_->deadline_) {
        if (output_->started_) {
            // A partially written frame cannot be abandoned while keeping the connection open.
            CheckCurl(CURLE_OPERATION_TIMEDOUT, "WebSocket send timed out");
        }
        const auto failure = TimeoutError("WebSocket operation timed out before sending");
        if (output_->flags_ == CURLWS_CLOSE) {
            std::lock_guard lock(mutex_);
            close_queued_ = false;
        }
        output_->ReleasePayload();
        output_->result_.set_exception(failure);
        output_.reset();
        Report(failure);
    }
    if (ping_ && now >= ping_->deadline_) {
        const auto failure = TimeoutError("WebSocket pong timed out");
        ping_->ReleasePayload();
        ping_->result_.set_exception(failure);
        ping_.reset();
        Report(failure);
    }
}

/**
 * @brief Attach a new WebSocket upgrade to the assigned reactor.
 * @param reactor The assigned libcurl I/O worker or its Multi handle.
 * @return Borrowed easy handle for the pending upgrade.
 */
CURL* WebSocketEventLoop::Begin(std::shared_ptr<CURLM> reactor) {
    if (cancelled_.load()) {
        Finish(nullptr);
        return nullptr;
    }
    session_ = std::make_shared<WebSocketSession>(url_, options_, std::move(reactor));
    std::string{}.swap(url_);
    return session_->UpgradeHandle();
}

/**
 * @brief Borrow the easy handle while the upgrade is pending.
 * @return Borrowed upgrade handle, or null after the upgrade finishes.
 */
CURL* WebSocketEventLoop::UpgradeHandle() const noexcept {
    return session_ ? session_->UpgradeHandle() : nullptr;
}

/**
 * @brief Publish a completed upgrade and queue the open event.
 * @param result Final libcurl result code.
 */
void WebSocketEventLoop::Upgraded(CURLcode result) {
    if (cancelled_.load()) {
        Finish(nullptr);
        return;
    }
    if (Clock::now() >= handshake_deadline_) {
        CheckCurl(CURLE_OPERATION_TIMEDOUT, "WebSocket handshake timed out");
    }
    session_->CompleteUpgrade(result);
    established_   = true;
    idle_deadline_ = Deadline(options_.receive_timeout_);
    connected_.store(true);
    opened_.set_value();
    Dispatch(0, true, events_.on_open_);
}

/**
 * @brief Advance one connection and report the next readiness interests.
 * @param wakeAt Earliest time the reactor should wake, reduced as needed.
 * @return Socket interests for an established connection, or no descriptor yet.
 */
std::optional<curl_waitfd> WebSocketEventLoop::Step(TimePoint& wakeAt) {
    if (finished_.load()) {
        return std::nullopt;
    }
    if (cancelled_.load()) {
        Finish(nullptr);
        return std::nullopt;
    }
    wakeAt = std::min(wakeAt, ExpirePending());
    if (!established_) {
        if (Clock::now() >= handshake_deadline_) {
            CheckCurl(CURLE_OPERATION_TIMEDOUT, "WebSocket handshake timed out");
        }
        wakeAt = std::min(wakeAt, handshake_deadline_);
        return std::nullopt;
    }

    ExpireActive(Clock::now());
    if (!peer_close_deadline_ && (read_ready_ || Clock::now() >= session_->MessageDeadline())) {
        bool received = false;
        auto message  = session_->TryReceiveEvent(read_ready_, received, pong_);
        if (received) {
            idle_deadline_ = Deadline(options_.receive_timeout_);
        }
        if (message && ProcessMessage(std::move(*message))) {
            Finish(nullptr);
            return std::nullopt;
        }
    }
    if (!peer_close_deadline_) {
        wakeAt = std::min(wakeAt, session_->MessageDeadline());
    }
    if (!closing_ && !peer_close_deadline_) {
        if (Clock::now() >= idle_deadline_) {
            Report(TimeoutError("WebSocket receive timed out"));
            idle_deadline_ = Deadline(options_.receive_timeout_);
        }
        wakeAt = std::min(wakeAt, idle_deadline_);
    }
    const bool discarded = BeginOutput();
    bool       sent      = false;
    if (output_ && (write_ready_ || !output_->started_)) {
        sent         = AdvanceOutput(*session_);
        write_ready_ = sent;
        if (!IsActive()) {
            Finish(nullptr);
            return std::nullopt;
        }
    }
    if ((read_ready_ && !peer_close_deadline_) || sent || discarded) {
        wakeAt = std::min(wakeAt, Clock::now());
    }
    for (const auto* operation : {&output_, &ping_, &closing_}) {
        if (*operation) {
            wakeAt = std::min(wakeAt, (*operation)->deadline_);
        }
    }
    wakeAt               = std::min(wakeAt, peer_close_deadline_.value_or(TimePoint::max()));
    const auto interests = static_cast<short>(
        (peer_close_deadline_ ? 0 : CURL_WAIT_POLLIN) | (output_ ? CURL_WAIT_POLLOUT : 0));
    return session_->PollSocket(interests);
}

/**
 * @brief Record readiness observed by the reactor.
 * @param events Readiness bits returned by libcurl's socket poll.
 */
void WebSocketEventLoop::Ready(short events) noexcept {
    if (events) {
        read_ready_  = true;
        write_ready_ = true;
    }
}

/**
 * @brief Release the transport and settle operations and callbacks for this connection.
 * @param failure Exception to propagate to the affected caller or handlers.
 */
void WebSocketEventLoop::Finish(std::exception_ptr failure) {
    if (finished_.load()) {
        return;
    }
    std::list<WebSocketOperation> pending;
    std::list<PendingRead> reads;
    {
        std::lock_guard lock(mutex_);
        terminal_ = true;
        connected_.store(false);
        pending.swap(pending_);
        pending_bytes_ = 0;
        reads.swap(reads_);
        messages_.clear();
        message_bytes_ = 0;
        message_reservation_.Reset();
    }
    if (session_) {
        session_->Disconnect();
        session_.reset();
    }
    pong_.reset();
    const auto closedError = [] {
        // Use the same exception capture path as errors thrown by the transport.
        try {
            throw Error(ErrorKind::TRANSPORT, "WebSocket connection is closed");
        } catch (...) {
            return std::current_exception();
        }
    };
    if (!established_) {
        opened_.set_exception(failure ? failure : closedError());
    }
    for (auto* operation : {&output_, &ping_, &closing_}) {
        if (*operation) {
            (*operation)->ReleasePayload();
            (*operation)->result_.set_exception(failure ? failure : closedError());
            operation->reset();
        }
    }
    for (auto& operation : pending) {
        operation.ReleasePayload();
        operation.result_.set_exception(closedError());
    }
    for (auto& read : reads) {
        read.result.set_exception(failure ? failure : closedError());
    }
    if (failure) {
        Report(failure, true);
    }
    Dispatch(0, true, events_.on_close_, std::move(close_));
    std::lock_guard lock(callback_mutex_);
    finished_.store(true);
    if (!callback_scheduled_ &&
        (events_.on_open_ || events_.on_message_ || events_.on_error_ || events_.on_close_)) {
        // Destruction can suppress every event, but the dispatcher still owns handler retirement.
        try {
            CallbackPool::WebSocket().Post([self = shared_from_this()] { self->RunCallbacks(); });
            callback_scheduled_ = true;
        } catch (...) {
            // If retirement cannot be queued, the last connection owner releases the handlers.
        }
    }
    if (!callback_scheduled_) {
        connection_slot_.Reset();
    }
}

/**
 * @brief Reserve callback queue space and schedule the dispatcher.
 * @param bytes Number of payload bytes retained by the queued callback.
 * @param terminal Whether this notification can use a reserved terminal queue slot.
 * @param task Work item to execute on a callback thread.
 * @return True if accepted or suppressed during shutdown.
 */
bool WebSocketEventLoop::PostCallback(
    std::size_t           bytes,
    bool                  terminal,
    std::function<void()> task) {
    auto&           pool = CallbackPool::WebSocket();
    std::lock_guard lock(callback_mutex_);
    if (!notify_.load()) {
        return true;
    }
    if ((!terminal && (callbacks_.size() >= options_.max_pending_operations_ ||
                       bytes > options_.max_pending_bytes_ - callback_bytes_)) ||
        !pool.TryReservePayload(bytes)) {
        return false;
    }
    try {
        callbacks_.emplace_back(bytes, std::move(task));
    } catch (...) {
        pool.ReleasePayload(bytes);
        throw;
    }
    if (!callback_scheduled_) {
        try {
            pool.Post([self = shared_from_this()] { self->RunCallbacks(); });
            callback_scheduled_ = true;
        } catch (...) {
            callbacks_.pop_back();
            pool.ReleasePayload(bytes);
            throw;
        }
    }
    callback_bytes_ += bytes;
    return true;
}

/**
 * @brief Deliver a bounded batch of FIFO callbacks and reschedule any remainder.
 */
void WebSocketEventLoop::RunCallbacks() {
    auto& pool = CallbackPool::WebSocket();
    for (;;) {
        for (int count = 0; count < 8; ++count) {
            Callback callback;
            {
                std::lock_guard lock(callback_mutex_);
                if (callbacks_.empty()) {
                    break;
                }
                callback_thread_ = std::this_thread::get_id();
                callback         = std::move(callbacks_.front());
                callbacks_.pop_front();
                callback_bytes_ -= callback.first;
            }
            if (notify_.load()) {
                callback.second();
            }
            callback.second = {};
            pool.ReleasePayload(callback.first);
        }
        std::unique_lock lock(callback_mutex_);
        callback_thread_ = {};
        callbacks_idle_.notify_all();
        if (callbacks_.empty()) {
            if (finished_.load()) {
                // End-of-stream handlers can release clients whose destructors reenter Shutdown.
                lock.unlock();
                events_ = {};
                lock.lock();
                connection_slot_.Reset();
            }
            callback_scheduled_ = false;
            return;
        }
        try {
            pool.Post([self = shared_from_this()] { self->RunCallbacks(); });
            return;
        } catch (...) {
            // Continue draining here if the pool cannot allocate another dispatch task.
        }
    }
}

/**
 * @brief Queue an application error without blocking the I/O worker.
 * @param failure Exception to propagate to the affected caller or handlers.
 * @param terminal Whether this notification can use a reserved terminal queue slot.
 */
void WebSocketEventLoop::Report(std::exception_ptr failure, bool terminal) {
    if (!cancelled_.load() && events_.on_error_) {
        static_cast<void>(PostCallback(0, terminal, [this, failure] { InvokeError(failure); }));
    }
}

/**
 * @brief Call the error handler without letting its exceptions escape.
 * @param failure Exception to propagate to the affected caller or handlers.
 */
void WebSocketEventLoop::InvokeError(std::exception_ptr failure) noexcept {
    if (!notify_.load() || !events_.on_error_) {
        return;
    }
    try {
        try {
            std::rethrow_exception(failure);
        } catch (const Error& error) {
            events_.on_error_(error);
        } catch (const std::exception& error) {
            events_.on_error_(Error(ErrorKind::TRANSPORT, error.what()));
        } catch (...) {
            events_.on_error_(Error(ErrorKind::TRANSPORT, "WebSocket callback failed"));
        }
    } catch (...) {
        // An error callback may throw, but the transport worker must still finish.
    }
}

}  // namespace Net::Detail
