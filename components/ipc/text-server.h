/**
 * @file text-server.h
 * @brief Serves asynchronous local text requests with an application callback.
 */

#ifndef XOS_IPC_TEXT_SERVER_H
#define XOS_IPC_TEXT_SERVER_H

#include "listener.h"

#include <functional>

namespace XOS::Ipc {

/**
 * @brief Owns a background listener for one text request and reply per connection.
 * @details Start serializes callbacks on one worker. StartConcurrent permits overlapping
 *          requests and callbacks. A callback can safely call Stop().
 */
class TextServer final {
public:

    /**
     * @brief Produces a reply. The request view is valid only during the callback.
     */
    using Handler = std::function<std::string(std::string_view)>;

    /**
     * @brief Receives a transport or application exception error from the worker.
     */
    using ErrorHandler = std::function<void(std::error_code)>;

    /**
     * @brief Publishes an address and starts handling requests in the background.
     * @param endpoint Local address to publish.
     * @param handler Callback that receives one request and returns its reply.
     * @param onError Optional callback for request failures and terminal listener errors.
     * @param peerTimeout Time allowed for one exchange after a client is accepted.
     * @return Owned server or a startup error. Unsupported builds return operation_not_supported.
     * @details A request failure leaves the server available. A terminal listener failure stops
     *          it. Startup waits only for the local bind and worker creation.
     */
    [[nodiscard]] static Result<TextServer> Start(
        const Endpoint&            endpoint,
        Handler                    handler,
        ErrorHandler               onError     = {},
        Common::Deadline::Duration peerTimeout = std::chrono::seconds(1));

    /**
     * @brief Serves up to four independent exchanges on background workers.
     * @param endpoint Local address to publish.
     * @param handler Thread-safe callback that receives one request and returns its reply.
     * @param onError Optional thread-safe observer of failures.
     * @param peerTimeout Time allowed for an exchange after accepting a client.
     * @return Owned server or a startup error. Unsupported builds return operation_not_supported.
     * @details A stalled client occupies only its own worker until its deadline. The native
     *          listen queue provides backpressure once all workers own a connection.
     *          Handlers may overlap and can finish in any order.
     */
    [[nodiscard]] static Result<TextServer> StartConcurrent(
        const Endpoint&            endpoint,
        Handler                    handler,
        ErrorHandler               onError     = {},
        Common::Deadline::Duration peerTimeout = std::chrono::seconds(1));

    /**
     * @brief Transfers ownership of a running or stopped server.
     * @param other Server to move from.
     */
    TextServer(TextServer&& other) noexcept;

    /**
     * @brief Requests shutdown of the current server and adopts another.
     * @param other Server to move from.
     * @return This object.
     */
    TextServer& operator=(TextServer&& other) noexcept;

    /**
     * @brief Requests shutdown without waiting for a running callback.
     */
    ~TextServer();

    /**
     * @brief Cancels waiting for a connection or request and returns immediately.
     * @details A request already handed to the handler may finish. Use WaitStopped() when
     *          the address or borrowed callback state needs to be released before continuing.
     */
    void Stop() noexcept;

    /**
     * @brief Waits for the listener, client channel and callback captures to be released.
     * @param deadline Latest time to wait.
     * @return True once stopped or moved from. Returns false at the deadline or on a server worker.
     */
    [[nodiscard]] bool WaitStopped(
        Common::Deadline deadline = Common::Deadline::After(kDefaultTimeout)) const noexcept;

private:

    struct State;

    /**
     * @brief Binds an address and starts the selected fixed number of workers.
     * @param endpoint Local address to publish.
     * @param handler Application request callback.
     * @param onError Optional error observer.
     * @param peerTimeout Time limit for each exchange.
     * @param concurrent True to start multiple independent workers.
     * @return Owned server or a startup error.
     */
    [[nodiscard]] static Result<TextServer> StartWorkers(
        const Endpoint&            endpoint,
        Handler                    handler,
        ErrorHandler               onError,
        Common::Deadline::Duration peerTimeout,
        bool                       concurrent);

    /**
     * @brief Adopts an active worker's shared shutdown state.
     * @param state Shared state kept alive by the worker until it stops.
     */
    explicit TextServer(std::shared_ptr<State> state) noexcept;

    /**
     * @brief Shared state of the server, empty only after a move.
     */
    std::shared_ptr<State> state_;
};

}  // namespace XOS::Ipc

#endif  // XOS_IPC_TEXT_SERVER_H
