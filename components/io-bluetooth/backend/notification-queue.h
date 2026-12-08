/**
 * @file notification-queue.h
 * @brief Declares the bounded, thread-safe queue for characteristic notifications.
 */

#ifndef XOS_IO_BLUETOOTH_BACKEND_NOTIFICATION_QUEUE_H
#define XOS_IO_BLUETOOTH_BACKEND_NOTIFICATION_QUEUE_H

#include "../notification.h"
#include "../result.h"

#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <future>
#include <mutex>
#include <optional>
#include <thread>

namespace XOS::Bluetooth::Detail {

/**
 * @brief Buffers updates while a remote connection is active.
 */
class NotificationQueue {
public:

    /**
     * @brief Stops the timer after completing outstanding waits.
     */
    ~NotificationQueue();

    /**
     * @brief Starts the notification stream for a new connection.
     * @return Stream generation used by callbacks to ignore events from previous connections.
     */
    std::uint64_t Begin();

    /**
     * @brief Ends the stream, dropping any unread updates and waking all waiters.
     * @param generation Ignore the event if it refers to an older generation.
     */
    void End(std::optional<std::uint64_t> generation = std::nullopt);

    /**
     * @brief Adds an update if the connection is active.
     * @param notification Update to move into the queue.
     * @param generation Ignore the event if it refers to an older generation.
     */
    void Push(Notification&& notification, std::optional<std::uint64_t> generation = std::nullopt);

    /**
     * @brief Waits for an update from the current connection.
     * @param timeout Maximum wait time in milliseconds.
     * @return Next update, timeout or disconnect error.
     */
    [[nodiscard]] Result<Notification> Wait(std::chrono::milliseconds timeout);

    /**
     * @brief Registers a waiter immediately against the connection active at submission.
     * @param timeout Maximum wait time in milliseconds.
     * @return Future containing the next update, timeout or disconnect error.
     */
    [[nodiscard]] std::future<Result<Notification>> WaitAsync(std::chrono::milliseconds timeout);

private:

    /**
     * @brief Tracks a future that will receive one update from the current connection.
     */
    struct Waiter {
        /**
         * @brief Absolute deadline in the monotonic clock.
         */
        std::chrono::steady_clock::time_point deadline_;
        /**
         * @brief Completes the caller with an update or portable error.
         */
        std::promise<Result<Notification>> result_;
    };

    /**
     * @brief Completes all async waiters while holding the stream lock.
     * @param error Terminal result to deliver.
     */
    void FinishWaiters(Error error);

    /**
     * @brief Expires pending async waits on a single timer thread.
     */
    void RunDeadlines();

    /**
     * @brief Lock protecting the queue, stream generation and connection flag.
     */
    std::mutex mutex_;
    /**
     * @brief Wakes readers on new data or a connection transition.
     */
    std::condition_variable changed_;
    /**
     * @brief Wakes the timer when a new deadline is registered or the queue closes.
     */
    std::condition_variable deadlines_changed_;
    /**
     * @brief Incoming notifications in arrival order.
     */
    std::deque<Notification> pending_;
    /**
     * @brief Outstanding async waits in registration order.
     */
    std::deque<Waiter> waiters_;
    /**
     * @brief Incremented on disconnect so an existing waiter cannot observe a replacement link.
     */
    std::uint64_t generation_ = 0;
    /**
     * @brief Whether updates are accepted for a connected device.
     */
    bool connected_ = false;
    /**
     * @brief Requests timer shutdown after the queue has completed outstanding waiters.
     */
    bool stopping_ = false;
    /**
     * @brief Thread started only when an async wait needs a deadline.
     */
    std::thread timer_;
};

}  // namespace XOS::Bluetooth::Detail

#endif  // XOS_IO_BLUETOOTH_BACKEND_NOTIFICATION_QUEUE_H
