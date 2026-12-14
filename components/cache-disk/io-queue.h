/**
 * @file io-queue.h
 * @brief Ordered background work with completion on the submitting thread.
 */

#ifndef CACHE_DISK_IO_QUEUE_H
#define CACHE_DISK_IO_QUEUE_H

#include <chrono>
#include <condition_variable>
#include <deque>
#include <functional>
#include <future>
#include <map>
#include <memory>
#include <mutex>
#include <thread>
#include <type_traits>
#include <utility>

namespace XOS::CacheDisk {

/**
 * @brief Owns one worker. Construct, dispatch completions and destroy on the owner thread.
 * @details Jobs must own their inputs and may throw. Completion callbacks must not throw
 * or destroy this queue. Jobs must never block waiting for work behind them.
 */
class IoQueue {
public:

    /**
     * @brief Starts the worker after all synchronization primitives are ready.
     */
    IoQueue();

    /**
     * @brief Drains accepted jobs and outstanding callbacks before returning.
     */
    ~IoQueue();

    /**
     * @brief Enqueues an owning callable in FIFO order within its priority.
     * @param work Operation moved into the queue.
     * @param priority Larger numbers run first among queued operations.
     * @return Future carrying its result or original exception.
     */
    template <typename Work>
    auto Submit(Work&& work, int priority = 0) {
        using Result = std::invoke_result_t<std::decay_t<Work>&>;
        std::packaged_task<Result()> job(std::forward<Work>(work));
        auto                         result = job.get_future();
        {
            std::lock_guard lock(mutex_);
            jobs_.emplace(priority, std::move(job));
        }
        ready_.notify_one();
        return result;
    }

    /**
     * @brief Registers an owner-thread completion for a previously queued operation.
     * @param result Future returned by this queue or an entry readiness notification.
     * @param callback Callable accepting the completed future by value.
     */
    template <typename Future, typename Callback>
    void Then(Future result, Callback&& callback) {
        CheckOwner();
        auto value = std::make_shared<Future>(std::move(result));
        auto callbackOwner =
            std::make_shared<std::decay_t<Callback>>(std::forward<Callback>(callback));
        completions_.emplace_back([value, callbackOwner](bool wait) mutable {
            if (!wait && value->wait_for(std::chrono::seconds(0)) != std::future_status::ready) {
                return false;
            }
            value->wait();
            (*callbackOwner)(std::move(*value));
            return true;
        });
    }

    /**
     * @brief Waits for previously queued jobs and dispatches registered completions.
     * @throws std::logic_error When invoked outside the owner thread.
     */
    void Drain();

    /**
     * @brief Dispatches completed jobs without waiting for disk activity.
     * @return Number of callbacks invoked by this pass.
     */
    std::size_t Poll();

private:

    /**
     * @brief Enforces callback thread affinity.
     * @throws std::logic_error On use from another thread.
     */
    void CheckOwner() const;

    /**
     * @brief Executes one job at a time outside the queue lock.
     */
    void Run();

    /**
     * @brief Owner of the callback list.
     */
    const std::thread::id owner_ = std::this_thread::get_id();

    /**
     * @brief Protects jobs and shutdown.
     */
    std::mutex mutex_;

    /**
     * @brief Signals new jobs and shutdown.
     */
    std::condition_variable ready_;

    /**
     * @brief Stable priority ordering for pending operations.
     */
    std::multimap<int, std::packaged_task<void()>, std::greater<int>> jobs_;

    /**
     * @brief Owner-only completion list in registration order.
     */
    std::deque<std::function<bool(bool)>> completions_;

    /**
     * @brief Worker exits after the last accepted task.
     */
    bool stopping_ = false;

    /**
     * @brief Joined before synchronization state is destroyed.
     */
    std::thread worker_;
};

}

#endif
