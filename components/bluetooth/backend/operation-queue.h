/**
 * @file operation-queue.h
 * @brief Serializes asynchronous Bluetooth operations on one reusable worker.
 */

#ifndef XOS_IO_BLUETOOTH_BACKEND_OPERATION_QUEUE_H
#define XOS_IO_BLUETOOTH_BACKEND_OPERATION_QUEUE_H

#include "../error.h"

#include <exception>
#include <functional>
#include <future>
#include <memory>
#include <optional>
#include <thread>
#include <type_traits>
#include <utility>

namespace XOS::Bluetooth::Detail {

struct OperationQueueState;

/**
 * @brief Runs a bounded FIFO of operations without changing synchronous caller affinity.
 */
class OperationQueue {
public:

    /**
     * @brief Creates an empty queue. The worker starts at the first successful submission.
     */
    OperationQueue();

    /**
     * @brief Stops the worker after admitted operations finish.
     */
    ~OperationQueue();

    /**
     * @brief Schedules one operation and returns its result independently of worker lifetime.
     * @tparam F Move-constructible callable that returns a Bluetooth result.
     * @param operation Operation to move into the queue. It owns any asynchronous input.
     * @return A future that is ready on completion or immediately if admission failed.
     */
    template <typename F>
    [[nodiscard]] auto Submit(F&& operation) -> std::future<std::invoke_result_t<F&>> {
        using Output = std::invoke_result_t<F&>;
        // Keep the callable out of the future's shared state so a completed future cannot
        // extend the lifetime of the session or its active connection.
        using Operation = std::optional<std::decay_t<F>>;
        auto task = std::make_shared<std::pair<std::promise<Output>, Operation>>(
            std::promise<Output>{}, std::forward<F>(operation));
        auto       future = task->first.get_future();
        const auto error  = Enqueue([task] {
            try {
                auto result = std::invoke(*task->second);
                // Release the captured session before waking a caller that may destroy its client.
                task->second.reset();
                task->first.set_value(std::move(result));
            } catch (...) {
                task->second.reset();
                task->first.set_exception(std::current_exception());
            }
        });
        if (error != Error::NONE) {
            task->first.set_value(Output(error));
        }
        return future;
    }

private:

    /**
     * @brief Queues the task and starts the worker if needed.
     * @param task Type-erased operation to move into the queue.
     * @return NONE if admitted, BUSY under backpressure, or a thread start failure.
     */
    [[nodiscard]] Error Enqueue(std::function<void()>&& task);

    /**
     * @brief Runs queued tasks until this queue shuts down.
     * @param state Worker state retained independently of the queue object.
     */
    static void Run(const std::shared_ptr<OperationQueueState>& state);

    /**
     * @brief State retained by the worker across queue shutdown.
     */
    std::shared_ptr<OperationQueueState> state_;
    /**
     * @brief Worker for this session, created on the first async operation.
     */
    std::thread worker_;
};

}  // namespace XOS::Bluetooth::Detail

#endif  // XOS_IO_BLUETOOTH_BACKEND_OPERATION_QUEUE_H
