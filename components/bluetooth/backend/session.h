/**
 * @file session.h
 * @brief Owns and serializes calls to the selected Bluetooth transport.
 */

#ifndef XOS_IO_BLUETOOTH_BACKEND_SESSION_H
#define XOS_IO_BLUETOOTH_BACKEND_SESSION_H

#include "../backend.h"
#include "../system-support.h"
#include "completed-future.h"

#include <functional>
#include <type_traits>

#if !defined(XOS_BLUETOOTH_NO_THREADS)
#include "notification-queue.h"
#include "operation-queue.h"

#include <mutex>
#include <optional>
#endif

namespace XOS::Bluetooth::Detail {

/**
 * @brief Holds the transport and preserves its lifetime across asynchronous calls.
 */
class Session {
public:

    /**
     * @brief Takes ownership of the transport.
     * @param backend Host implementation, or null to select the system backend.
     */
    explicit Session(std::unique_ptr<Backend>&& backend);

    /**
     * @brief Ends any remaining notification waits before releasing the transport.
     */
    ~Session();

    /**
     * @brief Gives unavailable transports priority over argument validation.
     * @return UNSUPPORTED without a transport, otherwise INVALID_ARGUMENT.
     */
    [[nodiscard]] Error InvalidArgument() const noexcept {
        return backend_ ? Error::INVALID_ARGUMENT : Error::UNSUPPORTED;
    }

    /**
     * @brief Checks for a command worker before copying potentially large caller inputs.
     * @return Whether asynchronous commands are supported by this session.
     */
    [[nodiscard]] bool CanSubmit() const noexcept {
#if defined(XOS_BLUETOOTH_NO_THREADS)
        return false;
#else
        return operations_.has_value();
#endif
    }

    /**
     * @brief Submits a session operation in asynchronous FIFO order.
     * @tparam F Callable that retains its session and owns its arguments.
     * @param operation Operation to move to the worker.
     * @return Future containing the operation result.
     */
    template <typename F>
    [[nodiscard]] auto Submit(F&& operation) -> Future<std::invoke_result_t<F&>> {
#if !defined(XOS_BLUETOOTH_NO_THREADS)
        if (CanSubmit()) {
            return operations_->Submit(std::forward<F>(operation));
        }
#else
        static_cast<void>(operation);
#endif
        return CompletedFuture<std::invoke_result_t<F&>>(Error::UNSUPPORTED);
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
        if (!backend_) {
            return Error::UNSUPPORTED;
        }
#if !defined(XOS_BLUETOOTH_NO_THREADS)
        const std::lock_guard lock(mutex_);
#endif
#if defined(__cpp_exceptions) || defined(_CPPUNWIND)
        try {
            return std::invoke(std::forward<F>(operation), *backend_);
        } catch (const std::bad_alloc&) {
            throw;
        } catch (...) {
            return Error::SYSTEM_ERROR;
        }
#else
        return std::invoke(std::forward<F>(operation), *backend_);
#endif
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
    [[nodiscard]] Future<Result<Notification>> WaitForNotificationAsync(
        std::chrono::milliseconds timeout);

private:

    /**
     * @brief Capabilities of the selected transport, independent of current radio state.
     */
    const XOS::SystemSupport support_;
    /**
     * @brief Native or injected transport, empty when the build has no system backend.
     */
    const std::unique_ptr<Backend> backend_;
#if !defined(XOS_BLUETOOTH_NO_THREADS)
    /**
     * @brief Serializes access to operations of the native backend.
     */
    std::mutex mutex_;
    /**
     * @brief Allocated only for sessions with a usable transport.
     */
    std::optional<OperationQueue> operations_;
#endif
};

}  // namespace XOS::Bluetooth::Detail

#endif  // XOS_IO_BLUETOOTH_BACKEND_SESSION_H
