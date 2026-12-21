/**
 * @file operation-queue.cc
 * @brief Manages admission, FIFO execution and teardown of Bluetooth commands.
 */

#include "operation-queue.h"

#include <condition_variable>
#include <deque>
#include <mutex>
#include <system_error>

namespace XOS::Bluetooth::Detail {
namespace {

/**
 * @brief Maximum number of queued operations behind the active command.
 */
constexpr std::size_t kMaxQueuedOperations = 64;

}  // namespace

/**
 * @brief Shared state the worker can finish using after its owner has shut down.
 */
struct OperationQueueState {
    /**
     * @brief Protects admission, shutdown and task ordering.
     */
    std::mutex mutex_;
    /**
     * @brief Signals new work or shutdown.
     */
    std::condition_variable changed_;
    /**
     * @brief Stores admitted requests in submission order.
     */
    std::deque<std::function<void()>> tasks_;
    /**
     * @brief Indicates that the worker should exit when the queue is empty.
     */
    bool stopping_ = false;
};

/**
 * @brief Creates the state without allocating a native worker thread.
 */
OperationQueue::OperationQueue() : state_(std::make_shared<OperationQueueState>()) {
}

/**
 * @brief Signals shutdown and releases the worker handle.
 */
OperationQueue::~OperationQueue() {
    if (!worker_.joinable()) {
        return;
    }
    {
        const std::lock_guard lock(state_->mutex_);
        state_->stopping_ = true;
    }
    state_->changed_.notify_one();
    // The last queued command can release the session on its own worker after completing.
    if (worker_.get_id() == std::this_thread::get_id()) {
        worker_.detach();
    } else {
        worker_.join();
    }
}

/**
 * @brief Admits an operation if the session queue has room.
 * @param task Type-erased command to move into the queue.
 * @return Admission status or the error from starting the worker.
 */
Error OperationQueue::Enqueue(std::function<void()>&& task) {
    {
        const std::lock_guard lock(state_->mutex_);
        if (state_->tasks_.size() >= kMaxQueuedOperations) {
            return Error::BUSY;
        }
        if (!worker_.joinable()) {
            try {
                worker_ = std::thread(&OperationQueue::Run, state_);
            } catch (const std::system_error&) {
                return Error::SYSTEM_ERROR;
            }
        }
        state_->tasks_.push_back(std::move(task));
    }
    state_->changed_.notify_one();
    return Error::NONE;
}

/**
 * @brief Executes admitted commands in order, outside the admission mutex.
 * @param state Queue state retained by the worker thread.
 */
void OperationQueue::Run(const std::shared_ptr<OperationQueueState>& state) {
    for (;;) {
        std::function<void()> task;
        {
            std::unique_lock lock(state->mutex_);
            state->changed_.wait(lock, [&] { return state->stopping_ || !state->tasks_.empty(); });
            if (state->tasks_.empty()) {
                return;
            }
            task = std::move(state->tasks_.front());
            state->tasks_.pop_front();
        }
        task();
    }
}

}  // namespace XOS::Bluetooth::Detail
