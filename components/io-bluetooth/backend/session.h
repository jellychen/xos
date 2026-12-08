/**
 * @file session.h
 * @brief Owns and serializes calls to the selected Bluetooth transport.
 */

#ifndef XOS_IO_BLUETOOTH_BACKEND_SESSION_H
#define XOS_IO_BLUETOOTH_BACKEND_SESSION_H

#include "../backend.h"
#include "notification-queue.h"
#include "operation-queue.h"

#include <functional>
#include <mutex>

namespace XOS::Bluetooth::Detail {

/**
 * @brief Holds the transport and preserves its lifetime across asynchronous calls.
 */
class Session {
public:

    /**
     * @brief Takes ownership of the transport.
     * @param backend Non-null implementation for this session.
     */
    explicit Session(std::unique_ptr<Backend>&& backend) : backend_(std::move(backend)) {
    }

    /**
     * @brief Ends any remaining notification waits before releasing the transport.
     */
    ~Session();

    /**
     * @brief Submits a session operation in asynchronous FIFO order.
     * @tparam F Callable that retains its session and owns its arguments.
     * @param operation Operation to move to the worker.
     * @return Future containing the operation result.
     */
    template <typename F>
    [[nodiscard]] auto Submit(F&& operation) {
        return operations_.Submit(std::forward<F>(operation));
    }

    /**
     * @brief Executes a validated transport operation under the session lock.
     * @tparam F Callable accepting a transport reference.
     * @param operation Operation to invoke.
     * @return The transport's result or a portable error for a native exception.
     * @throws std::bad_alloc If memory allocation fails.
     */
    template <typename F>
    [[nodiscard]] auto Invoke(F&& operation) -> std::invoke_result_t<F, Backend&> {
        const std::lock_guard lock(mutex_);
        try {
            return std::invoke(std::forward<F>(operation), *backend_);
        } catch (const std::bad_alloc&) {
            throw;
        } catch (...) {
            return Error::SYSTEM_ERROR;
        }
    }

    /**
     * @brief Establishes a connection and opens the notification queue.
     * @param deviceId Opaque ID from the transport's scan.
     * @return Connection status.
     */
    [[nodiscard]] Action Connect(const std::string& deviceId);

    /**
     * @brief Closes the active connection and its notification queue.
     * @return Disconnect status.
     */
    [[nodiscard]] Action Disconnect();

    /**
     * @brief Waits for an incoming notification without locking the transport.
     * @param timeout Maximum wait in milliseconds.
     * @return Incoming event or wait failure.
     */
    [[nodiscard]] Result<Notification> WaitForNotification(std::chrono::milliseconds timeout);

    /**
     * @brief Registers a notification waiter for the active connection.
     * @param timeout Maximum wait in milliseconds.
     * @return Future containing the notification or an error.
     */
    [[nodiscard]] std::future<Result<Notification>> WaitForNotificationAsync(
        std::chrono::milliseconds timeout);

private:

    /**
     * @brief Serializes access to operations of the native backend.
     */
    std::mutex mutex_;
    /**
     * @brief Owned native or host-provided Bluetooth transport.
     */
    std::unique_ptr<Backend> backend_;
    /**
     * @brief Orders asynchronous commands and reuses one worker per session.
     */
    OperationQueue operations_;
};

}  // namespace XOS::Bluetooth::Detail

#endif  // XOS_IO_BLUETOOTH_BACKEND_SESSION_H
