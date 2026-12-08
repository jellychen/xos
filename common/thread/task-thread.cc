/**
 * @file task-thread.cc
 * @brief Owns the lifecycle of a dedicated task and timer dispatcher.
 */

#include "task-thread.h"
#include "event-looper.h"
#include "sequence-token.h"
#include "../diagnostics/log.h"

#include <exception>
#include <future>
#include <new>

namespace XOS::Common {
namespace {

/**
 * @brief Result used to publish the worker's posting handle to the starter.
 */
using ReadyResult = Result<SequencedTaskRunner, std::error_code>;

/**
 * @brief Initialize the loop on its owner and translate setup exceptions.
 * @param capacity Maximum queued task count.
 * @return Owned loop or its setup error.
 */
EventLooper::CreateResult CreateWorkerLoop(std::size_t capacity) noexcept {
    try {
        return EventLooper::Create(EventLooper::Mode::TASKS, capacity);
    } catch (const std::system_error& error) {
        return EventLooper::CreateResult::Failure(error.code());
    } catch (const std::bad_alloc&) {
        return EventLooper::CreateResult::Failure(
            std::make_error_code(std::errc::not_enough_memory));
    } catch (...) {
        return EventLooper::CreateResult::Failure(std::make_error_code(std::errc::io_error));
    }
}

/**
 * @brief Publish the worker's handles and run its event loop until closed.
 * @param capacity Maximum queued task count.
 * @param ready Channel reporting startup to the creating thread.
 */
void RunTaskThread(std::size_t capacity, std::promise<ReadyResult> ready) {
    // The worker keeps exclusive ownership of the loop until all claimed work has returned.
    auto created = CreateWorkerLoop(capacity);
    if (!created) {
        ready.set_value(ReadyResult::Failure(created.GetError()));
        return;
    }
    auto& loop = *created.GetValue();
    ready.set_value(ReadyResult::Success(loop.GetTaskRunner()));

    for (;;) {
        try {
            // Run releases its dispatch guard before propagating a callback exception.
            const auto result = loop.Run();
            if (!result) {
                Log(LogLevel::FAILURE, "TaskThread event loop failed");
            }
            return;
        } catch (const std::exception& error) {
            Log(LogLevel::FAILURE, error.what());
        } catch (...) {
            Log(LogLevel::FAILURE, "TaskThread callback threw an unknown exception");
        }
    }
}

}  // namespace

/**
 * @brief Start a worker and wait for its initialization result.
 * @param capacity Positive limit on queued tasks.
 * @return Started worker or an allocation, thread creation or setup error.
 */
TaskThread::StartResult TaskThread::Start(std::size_t capacity) {
    if (capacity == 0) {
        return StartResult::Failure(std::make_error_code(std::errc::invalid_argument));
    }
    try {
        // Allocate the owner before starting so an allocation failure cannot abandon a worker.
        auto worker = std::unique_ptr<TaskThread>(new TaskThread());
        // Publish the fully initialized posting handle before returning to the caller.
        std::promise<ReadyResult> ready;
        auto                      initialized = ready.get_future();
        worker->worker_ = std::thread(&RunTaskThread, capacity, std::move(ready));
        auto result     = initialized.get();
        if (!result) {
            return StartResult::Failure(result.GetError());
        }
        worker->runner_ = std::move(result).GetValue();
        return StartResult::Success(std::move(worker));
    } catch (const std::system_error& error) {
        return StartResult::Failure(error.code());
    } catch (const std::bad_alloc&) {
        return StartResult::Failure(std::make_error_code(std::errc::not_enough_memory));
    }
}

/**
 * @brief Close the queue and release ownership of the worker.
 */
TaskThread::~TaskThread() {
    RequestStop(StopMode::DISCARD_PENDING);
    if (!worker_.joinable()) {
        return;
    }
    if (IsCurrentThread()) {
        // The worker owns its loop and never touches this object after initialization.
        worker_.detach();
    } else {
        worker_.join();
    }
}

/**
 * @brief Return the worker's weak posting handle.
 * @return A copy of the posting handle.
 */
SequencedTaskRunner TaskThread::GetTaskRunner() const noexcept {
    return runner_;
}

/**
 * @brief Return the posting handle registered by the current event loop.
 * @return A copy of the current task runner.
 */
SequencedTaskRunner TaskThread::CurrentTaskRunner() noexcept {
    return EventLooper::CurrentTaskRunner();
}

/**
 * @brief Return the timer queue registered by the current event loop.
 * @return Borrowed timer or null.
 */
Timer* TaskThread::CurrentTimer() noexcept {
    return Timer::Current();
}

/**
 * @brief Compare this worker's identity with the calling thread.
 * @return True on the worker, including during its cleanup.
 */
bool TaskThread::IsCurrentThread() const noexcept {
    return runner_.owning_thread_ != 0 && runner_.owning_thread_ == Detail::CurrentThreadToken();
}

/**
 * @brief Transfer runnable work to this thread.
 * @param task Callback transferred on success.
 * @return True when the queue accepted the callback.
 */
bool TaskThread::TryPost(Task&& task) const {
    return runner_.TryPost(std::move(task));
}

/**
 * @brief Transfer work with a relative steady-clock deadline.
 * @param task Callback transferred on success.
 * @param delay Delay before the callback becomes eligible.
 * @return True when the queue accepted the callback.
 */
bool TaskThread::TryPostDelayed(Task&& task, Deadline::Duration delay) const {
    return runner_.TryPostAt(std::move(task), Deadline::After(delay).GetTimePoint());
}

/**
 * @brief Close a retained queue without borrowing the worker's looper.
 * @param mode Whether to discard work that was already ready.
 */
void TaskThread::RequestStop(StopMode mode) noexcept {
    // Retaining the queue avoids touching a looper that may be exiting concurrently.
    if (auto state = runner_.queue_.lock()) {
        TaskQueue::CloseState(std::move(state), mode == StopMode::DISCARD_PENDING);
    }
}

/**
 * @brief Wait until the worker exits, avoiding a self-join.
 * @return Success or a thread join error.
 */
Result<void, std::error_code> TaskThread::Join() {
    using JoinResult = Result<void, std::error_code>;
    if (IsCurrentThread()) {
        return JoinResult::Failure(std::make_error_code(std::errc::resource_deadlock_would_occur));
    }
    try {
        // Wait before claiming the thread object so multiple external joiners serialize.
        const std::lock_guard lock(join_mutex_);
        if (worker_.joinable()) {
            worker_.join();
        }
    } catch (const std::system_error& error) {
        return JoinResult::Failure(error.code());
    }
    return JoinResult::Success();
}

/**
 * @brief Close the queue and wait for the worker to exit.
 * @param mode Whether to discard ready callbacks.
 * @return The result of joining the worker.
 */
Result<void, std::error_code> TaskThread::Stop(StopMode mode) {
    RequestStop(mode);
    return Join();
}

}  // namespace XOS::Common
