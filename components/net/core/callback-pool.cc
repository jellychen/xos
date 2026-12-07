/**
 * @file callback-pool.cc
 * @brief Schedules HTTP and WebSocket application callbacks on separate pools.
 */

#include "callback-pool.h"

namespace Net::Detail {

/**
 * @brief Start the shared application callback workers.
 */
CallbackPool::CallbackPool() {
    try {
        for (auto& worker : workers_) {
            worker = std::thread(&CallbackPool::Run, this);
        }
    } catch (...) {
        Shutdown();
        throw;
    }
}

/**
 * @brief Request worker shutdown and let accepted callbacks drain.
 */
CallbackPool::~CallbackPool() {
    Shutdown();
}

void CallbackPool::Shutdown() noexcept {
    {
        std::lock_guard lock(mutex_);
        stopping_ = true;
    }
    ready_.notify_all();
    for (auto& worker : workers_) {
        if (worker.joinable()) {
            worker.join();
        }
    }
}

/**
 * @brief Access the dispatcher for HTTP request completions.
 * @return The process-wide HTTP callback pool.
 */
CallbackPool& CallbackPool::Http() {
    static CallbackPool pool;
    return pool;
}

/**
 * @brief Access the dispatcher for asynchronous WebSocket events.
 * @return The process-wide WebSocket callback pool.
 */
CallbackPool& CallbackPool::WebSocket() {
    static CallbackPool pool;
    return pool;
}

/**
 * @brief Access the dispatcher for packet capture callbacks.
 * @return The process-wide capture callback pool.
 */
CallbackPool& CallbackPool::Capture() {
    static CallbackPool pool;
    return pool;
}

/**
 * @brief Reserve space for payload data before queuing a callback.
 * @param bytes Number of payload bytes the callback will retain.
 * @return True if the bytes were reserved.
 */
bool CallbackPool::TryReservePayload(std::size_t bytes) noexcept {
    return payload_budget_.TryReserve(bytes);
}

/**
 * @brief Return reserved space after the callback releases its payload.
 * @param bytes Number of previously reserved payload bytes to return.
 */
void CallbackPool::ReleasePayload(std::size_t bytes) noexcept {
    payload_budget_.Release(bytes);
}

/**
 * @brief Queue work for application callback dispatch.
 * @param task Work item to execute on a callback thread.
 */
void CallbackPool::Post(std::function<void()> task) {
    {
        std::lock_guard lock(mutex_);
        tasks_.push_back(std::move(task));
    }
    ready_.notify_one();
}

/**
 * @brief Poll or dispatch the work owned by this worker.
 */
void CallbackPool::Run() {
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

}  // namespace Net::Detail
