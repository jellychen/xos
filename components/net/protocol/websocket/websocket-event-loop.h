/**
 * @file websocket-event-loop.h
 * @brief Request queue, protocol state and ordered callbacks for one connection.
 */

#ifndef NXR_NET_PROTOCOL_WEBSOCKET_WEBSOCKET_EVENT_LOOP_H
#define NXR_NET_PROTOCOL_WEBSOCKET_WEBSOCKET_EVENT_LOOP_H

#include "websocket-events.h"
#include "websocket-operation.h"
#include "websocket-session.h"

#include <atomic>
#include <condition_variable>
#include <future>
#include <list>
#include <thread>

namespace Net::Detail {

class WebSocketReactor;

/**
 * @brief Orders commands and callback delivery for a single asynchronous connection.
 */
class WebSocketEventLoop final : public std::enable_shared_from_this<WebSocketEventLoop> {
public:

    /**
     * @brief Create an event-driven connection with separate I/O and callback scheduling.
     * @param options Operation or session settings.
     */
    explicit WebSocketEventLoop(const WebSocketOptions& options);

    /**
     * @brief Enqueue the connection and return its upgrade future.
     * @param url Absolute URL or request path accepted by this operation.
     * @param events Application handlers taken after the connection is admitted.
     * @return Future for the connection's handshake.
     */
    [[nodiscard]] std::future<void> Start(std::string_view url, WebSocketEvents&& events);

    /**
     * @brief Copy and queue a text or binary frame for asynchronous sending.
     * @param data Input bytes borrowed for the duration of the call.
     * @param flags libcurl WebSocket frame type flags.
     * @return Future settled when the frame is sent or fails.
     */
    [[nodiscard]] std::future<void> Send(std::string_view data, unsigned int flags);

    [[nodiscard]] std::future<WebSocketMessage> Receive(std::chrono::milliseconds timeout);

    /**
     * @brief Queue a ping operation whose future completes on its matching pong.
     * @param data Input bytes borrowed for the duration of the call.
     * @return Future settled when a matching pong arrives or the operation fails.
     */
    [[nodiscard]] std::future<void> Ping(std::string_view data);

    /**
     * @brief Queue a close frame and return its handshake future.
     * @param code WebSocket wire close status.
     * @param reason Optional UTF-8 close reason.
     * @return Future settled after the close handshake or its deadline.
     */
    [[nodiscard]] std::future<void> Close(std::uint16_t code, std::string_view reason);

    /**
     * @brief Check whether the session currently accepts WebSocket traffic.
     * @return True while the connection is open for application traffic.
     */
    [[nodiscard]] bool IsOpen() const;

    /**
     * @brief Check whether the current connection still owns pending work.
     * @return True before cancellation or terminal completion.
     */
    [[nodiscard]] bool IsActive() const;

    /**
     * @brief Check whether both I/O and callback dispatch are complete.
     * @return True after I/O and application callbacks have drained.
     */
    [[nodiscard]] bool Finished() const;

    /**
     * @brief Request immediate termination on the reactor.
     */
    void Cancel();

    /**
     * @brief Suppress queued callbacks and wait for an active handler when safe.
     */
    void Shutdown();

private:

    friend class WebSocketReactor;
    using TimePoint = WebSocketSession::TimePoint;
    using Callback  = std::pair<std::size_t, std::function<void()>>;

    struct PendingRead {
        TimePoint deadline;
        std::promise<WebSocketMessage> result;
    };

    void DeliverRead(WebSocketMessage message);

    /**
     * @brief Reserve queue space and publish an outgoing operation.
     * @param flags libcurl WebSocket frame type flags.
     * @param payload Frame payload bytes; asynchronous calls copy them before returning.
     * @param timeout Operation time budget in milliseconds.
     * @return Future settled when the operation finishes or expires.
     */
    [[nodiscard]] std::future<void>
    Submit(unsigned int flags, std::string_view payload, std::chrono::milliseconds timeout);

    /**
     * @brief Fail timed-out outgoing operations and find the next deadline.
     * @return Earliest remaining queued deadline.
     */
    [[nodiscard]] TimePoint ExpirePending();

    /**
     * @brief Claim the next outgoing operation when its ordering constraints allow it.
     * @return Next operation, or an empty optional when none can be admitted.
     */
    [[nodiscard]] std::optional<WebSocketOperation> NextWork();

    /**
     * @brief Select and validate the next frame to write.
     * @return True when an operation was rejected and work should be checked again.
     */
    [[nodiscard]] bool BeginOutput();

    /**
     * @brief Continue the current frame and advance its completion state.
     * @param session Live transport for this connection.
     * @return True after the current transmission made completion progress.
     */
    [[nodiscard]] bool AdvanceOutput(WebSocketSession& session);

    /**
     * @brief Match control replies or enqueue a completed application message.
     * @param message Complete event or control message read from the peer.
     * @return True when the peer completed the close handshake.
     */
    [[nodiscard]] bool ProcessMessage(WebSocketMessage message);

    /**
     * @brief Resolve the close handshake and reject new work.
     * @param operation Frame operation whose close completion is being resolved.
     */
    void CompleteClose(std::optional<WebSocketOperation>& operation);

    /**
     * @brief Enforce deadlines for the active send, pong and close wait.
     * @param now Current steady-clock time.
     */
    void ExpireActive(TimePoint now);

    /**
     * @brief Attach a new WebSocket upgrade to the assigned reactor.
     * @param reactor The assigned libcurl I/O worker or its Multi handle.
     * @return Borrowed easy handle for the pending upgrade.
     */
    CURL* Begin(std::shared_ptr<CURLM> reactor);

    /**
     * @brief Publish a completed upgrade and queue the open event.
     * @param result Final libcurl result code.
     */
    void Upgraded(CURLcode result);

    /**
     * @brief Borrow the easy handle while the upgrade is pending.
     * @return Borrowed upgrade handle, or null after the upgrade finishes.
     */
    [[nodiscard]] CURL* UpgradeHandle() const noexcept;

    /**
     * @brief Advance one connection and report the next readiness interests.
     * @param wakeAt Earliest time the reactor should wake, reduced as needed.
     * @return Socket interests for an established connection, or no descriptor yet.
     */
    [[nodiscard]] std::optional<curl_waitfd> Step(TimePoint& wakeAt);

    /**
     * @brief Record readiness observed by the reactor.
     * @param events Readiness bits returned by libcurl's socket poll.
     */
    void Ready(short events) noexcept;

    /**
     * @brief Release the transport and settle operations and callbacks for this connection.
     * @param failure Exception to propagate to the affected caller or handlers.
     */
    void Finish(std::exception_ptr failure);

    /**
     * @brief Reserve callback queue space and schedule the dispatcher.
     * @param bytes Number of payload bytes retained by the queued callback.
     * @param terminal Whether this notification can use a reserved terminal queue slot.
     * @param task Work item to execute on a callback thread.
     * @return True if accepted or suppressed during shutdown.
     */
    [[nodiscard]] bool PostCallback(std::size_t bytes, bool terminal, std::function<void()> task);

    /**
     * @brief Deliver a bounded batch of FIFO callbacks and reschedule any remainder.
     */
    void RunCallbacks();

    /**
     * @brief Queue an application error without blocking the I/O worker.
     * @param failure Exception to propagate to the affected caller or handlers.
     * @param terminal Whether this notification can use a reserved terminal queue slot.
     */
    void Report(std::exception_ptr failure, bool terminal = false);

    /**
     * @brief Call the error handler without letting its exceptions escape.
     * @param failure Exception to propagate to the affected caller or handlers.
     */
    void InvokeError(std::exception_ptr failure) noexcept;

    /**
     * @brief Post a typed callback with owned arguments.
     * @param bytes Number of payload bytes retained by the queued callback.
     * @param terminal Whether this notification can use a reserved terminal queue slot.
     * @param handler Application callback to schedule.
     * @param args Arguments captured by the queued handler.
     * @return True if the callback was accepted or was absent.
     */
    template <typename Handler, typename... Args>
    bool Dispatch(std::size_t bytes, bool terminal, const Handler& handler, Args&&... args) {
        if (!handler) {
            return true;
        }
        return PostCallback(bytes, terminal, [this, &handler, ... args = std::forward<Args>(args)] {
            try {
                handler(args...);
            } catch (...) {
                InvokeError(std::current_exception());
            }
        });
    }

    /**
     * @brief Owned configuration for the session, connection or request.
     */
    WebSocketOptions options_;

    /**
     * @brief Application handlers owned through the final queued callback.
     */
    WebSocketEvents events_;

    /**
     * @brief Worker assigned to this session for its I/O lifetime.
     */
    WebSocketReactor& reactor_;

    /**
     * @brief Owned URL text.
     */
    std::string url_;

    /**
     * @brief Promise settled by handshake success or failure.
     */
    std::promise<void> opened_;

    /**
     * @brief Absolute upgrade deadline.
     */
    TimePoint handshake_deadline_;

    /**
     * @brief Next idle receive deadline.
     */
    TimePoint idle_deadline_;

    /**
     * @brief Whether the connection completed its upgrade.
     */
    bool established_ = false;

    /**
     * @brief Whether the reactor may attempt to read without waiting.
     */
    bool read_ready_ = true;

    /**
     * @brief Whether the reactor may attempt to write without waiting.
     */
    bool write_ready_ = true;

    /**
     * @brief Owned transport for the current connection.
     */
    std::shared_ptr<WebSocketSession> session_;

    /**
     * @brief Current outgoing frame, including its send progress.
     */
    std::optional<WebSocketOperation> output_;

    /**
     * @brief Latest peer Ping awaiting a Pong between outgoing frames.
     */
    std::optional<std::string> pong_;

    /**
     * @brief Operation waiting for a corresponding pong.
     */
    std::optional<WebSocketOperation> ping_;

    /**
     * @brief Local close operation waiting for the peer's close reply.
     */
    std::optional<WebSocketOperation> closing_;

    /**
     * @brief Deadline to acknowledge a peer-initiated close, if present.
     */
    std::optional<TimePoint> peer_close_deadline_;

    /**
     * @brief Close event to deliver when the connection finishes.
     */
    WebSocketMessage close_{WebSocketMessageType::CLOSE, {}, std::nullopt};

    /**
     * @brief Serializes access to application-facing queues and state.
     */
    mutable std::mutex mutex_;

    /**
     * @brief Asynchronous operations waiting for admission; protected by the queue mutex.
     */
    std::list<WebSocketOperation> pending_;

    /**
     * @brief Total payload bytes currently queued for this connection.
     */
    std::size_t pending_bytes_ = 0;

    /** @brief FIFO receives and messages buffered by the reactor, guarded by mutex_. */
    std::list<PendingRead> reads_;
    std::deque<WebSocketMessage> messages_;
    std::size_t message_bytes_ = 0;
    PayloadReservation message_reservation_;
    bool has_message_handler_ = false;

    /**
     * @brief Whether the operation queue has reached its terminal state.
     */
    bool terminal_ = false;

    /**
     * @brief Whether producers may submit new frames.
     */
    bool accepting_ = true;

    /**
     * @brief Whether a close frame is waiting in the outgoing queue.
     */
    bool close_queued_ = false;

    /**
     * @brief Application-visible indication of a completed upgrade.
     */
    std::atomic<bool> connected_ = false;

    /**
     * @brief Whether the application requested cancellation.
     */
    std::atomic<bool> cancelled_ = false;

    /**
     * @brief Whether the I/O side has released the connection.
     */
    std::atomic<bool> finished_ = false;

    /**
     * @brief Serializes callback queue ownership and accounting.
     */
    mutable std::mutex callback_mutex_;

    /**
     * @brief Signals when no callback is executing.
     */
    std::condition_variable callbacks_idle_;

    /**
     * @brief Handlers or notifications waiting for callback dispatch.
     */
    std::deque<Callback> callbacks_;

    /**
     * @brief Process-wide admission slot retained through I/O and final callback delivery.
     */
    PayloadReservation connection_slot_;

    /**
     * @brief Thread executing a handler, used to avoid self-waiting on shutdown.
     */
    std::thread::id callback_thread_;

    /**
     * @brief Total retained payload bytes in the callback queue.
     */
    std::size_t callback_bytes_ = 0;

    /**
     * @brief Whether a callback batch is scheduled or running.
     */
    bool callback_scheduled_ = false;

    /**
     * @brief Whether queued application handlers may still be invoked.
     */
    std::atomic<bool> notify_ = true;
};

}  // namespace Net::Detail

#endif  // NXR_NET_PROTOCOL_WEBSOCKET_WEBSOCKET_EVENT_LOOP_H
