/**
 * @file async-queue.cc
 * @brief Dispatches queued native clipboard requests without holding a callback lock.
 */

#if !defined(__EMSCRIPTEN__) && !defined(__wasi__)

#include "async-queue.h"
#include "operation.h"

namespace XOS::Clipboard::Detail {

/**
 * @brief Accept one request and try to dispatch it without holding the submission lock.
 * @param request Closure that dispatches and completes the request.
 */
void AsyncQueue::Submit(std::function<void()> request) {
    {
        std::lock_guard lock(mutex_);
        pending_.push_back(std::move(request));
    }
    Pump();
}

/**
 * @brief Retire the dispatched request and resume any queued work.
 */
void AsyncQueue::Finish() noexcept {
    {
        std::lock_guard lock(mutex_);
        running_ = false;
    }
    Pump();
}

/**
 * @brief Dispatch each ready request until one completes asynchronously or the queue is idle.
 */
void AsyncQueue::Pump() noexcept {
    std::unique_lock lock(mutex_);
    if (pumping_ || running_ || pending_.empty()) {
        return;
    }
    pumping_ = true;
    while (!running_ && !pending_.empty() && Operation::TryAcquire()) {
        auto request = std::move(pending_.front());
        pending_.pop_front();
        running_ = true;
        lock.unlock();
        request();
        // A finished dispatch can release its host and invoke custom capture destructors.
        request = {};
        lock.lock();
    }
    pumping_ = false;
}

}  // namespace XOS::Clipboard::Detail

#endif
