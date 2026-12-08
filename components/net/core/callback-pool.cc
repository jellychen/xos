/**
 * @file callback-pool.cc
 * @brief Runs all application-facing Net callbacks on a single shared background thread.
 */

#include "callback-pool.h"
#include "error.h"

#include <condition_variable>
#include <deque>
#include <mutex>
#include <thread>
#include <utility>

namespace Net::Detail {
namespace {

/**
 * @brief Owns the one FIFO dispatcher shared by the Net protocol backends.
 */
class CallbackDispatcher final {
public:

    /**
     * @brief Start the process-wide callback worker.
     * @throws std::system_error If the worker cannot start.
     */
    CallbackDispatcher() : worker_(&CallbackDispatcher::Run, this) {
    }

    /**
     * @brief Stop accepting work, drain accepted callbacks, and join the single worker.
     */
    ~CallbackDispatcher() {
        {
            const std::lock_guard lock(mutex_);
            stopping_ = true;
        }
        ready_.notify_one();
        worker_.join();
    }

    /**
     * @brief Transfer an application callback into the shared FIFO.
     * @param task Owned callback work item.
     * @throws Error If dispatch is shutting down.
     * @throws std::bad_alloc If the queue cannot grow.
     */
    void Post(std::function<void()> task) {
        bool wake;
        {
            const std::lock_guard lock(mutex_);
            if (stopping_) {
                throw Error(ErrorKind::CANCELLED, "Net callback dispatcher is shutting down");
            }
            wake = tasks_.empty();
            tasks_.push_back(std::move(task));
        }
        // Only an empty queue can leave the worker asleep.
        if (wake) {
            ready_.notify_one();
        }
    }

private:

    /**
     * @brief Invoke callbacks serially without holding the queue mutex.
     */
    void Run() {
        for (;;) {
            std::function<void()> task;
            {
                std::unique_lock lock(mutex_);
                ready_.wait(lock, [this] { return stopping_ || !tasks_.empty(); });
                if (tasks_.empty()) {
                    return;
                }
                task = std::move(tasks_.front());
                tasks_.pop_front();
            }
            task();
        }
    }

    /**
     * @brief Coordination state for producers, the worker, and shutdown.
     */
    std::mutex                        mutex_;
    std::condition_variable           ready_;
    std::deque<std::function<void()>> tasks_;
    bool                              stopping_ = false;

    /**
     * @brief Only thread that invokes application callbacks for Net.
     */
    std::thread worker_;
};

/**
 * @brief Access the single application callback dispatcher for this process.
 * @return Borrowed dispatcher that outlives the protocol backends that initialize it.
 */
CallbackDispatcher& Dispatcher() {
    static CallbackDispatcher dispatcher;
    return dispatcher;
}

}  // namespace

/**
 * @brief Access the HTTP payload budget and initialize the shared dispatcher.
 * @return Process-wide HTTP callback admission state.
 */
CallbackPool& CallbackPool::Http() {
    static constinit CallbackPool pool;
    Dispatcher();
    return pool;
}

/**
 * @brief Access the WebSocket payload budget and initialize the shared dispatcher.
 * @return Process-wide WebSocket callback admission state.
 */
CallbackPool& CallbackPool::WebSocket() {
    static constinit CallbackPool pool;
    Dispatcher();
    return pool;
}

/**
 * @brief Access packet callback dispatch through the shared worker.
 * @return Process-wide packet capture callback state.
 */
CallbackPool& CallbackPool::Capture() {
    static constinit CallbackPool pool;
    Dispatcher();
    return pool;
}

/**
 * @brief Initialize the shared dispatcher before starting an SSDP operation.
 * @return Process-wide SSDP callback state.
 */
CallbackPool& CallbackPool::Ssdp() {
    static constinit CallbackPool pool;
    Dispatcher();
    return pool;
}

/**
 * @brief Provide a shared budget for callback-mode operation results.
 */
CallbackPool& CallbackPool::Operations() {
    static constinit CallbackPool pool;
    Dispatcher();
    return pool;
}

/**
 * @brief Create an empty reservation backed by the protocol's retained payload budget.
 * @return Reservation that releases charged bytes on destruction.
 */
PayloadReservation CallbackPool::MakePayloadReservation() noexcept {
    return PayloadReservation(payload_budget_);
}

/**
 * @brief Reserve space for payload data retained by this protocol's callback.
 * @param bytes Number of payload bytes the callback will retain.
 * @return True if the bytes were reserved.
 */
bool CallbackPool::TryReservePayload(std::size_t bytes) noexcept {
    return payload_budget_.TryReserve(bytes);
}

/**
 * @brief Return payload capacity when this protocol's callback releases it.
 * @param bytes Number of previously reserved payload bytes to return.
 */
void CallbackPool::ReleasePayload(std::size_t bytes) noexcept {
    payload_budget_.Release(bytes);
}

/**
 * @brief Queue an application callback on the single shared dispatcher.
 * @param task Work item to execute on the callback thread.
 * @throws Error If the dispatcher is shutting down.
 * @throws std::bad_alloc If work cannot be queued.
 */
void CallbackPool::Post(std::function<void()> task) {
    Dispatcher().Post(std::move(task));
}

}  // namespace Net::Detail
