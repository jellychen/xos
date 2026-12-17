/**
 * @file async-task-container.cc
 * @brief Joins every submitted task before reporting the first exception.
 */

#include "async-task-container.h"

namespace XOS::TS::Base {

/**
 * @brief Keeps build-specific scheduling details out of the public container layout.
 */
struct AsyncTaskContainer::Bucket {
#ifndef TS_SERIAL
    /**
     * @brief Tracks in-flight tasks until the owner joins the batch.
     */
    TaskGroup group_;
#endif

    /**
     * @brief Completed tasks, including tasks that propagated an exception.
     */
    std::atomic<size_t> finish_count_ = 0;

    /**
     * @brief Protects the first error until the caller consumes it.
     */
    std::mutex mutex_;

    /**
     * @brief Earliest pending error, or null after a successful join.
     */
    std::exception_ptr error_;
};

/**
 * @brief Initializes the async task container with its default state.
 */
AsyncTaskContainer::AsyncTaskContainer() : bucket_(std::make_shared<Bucket>()) {
}

/**
 * @brief Releases the resources held by this async task container.
 */
AsyncTaskContainer::~AsyncTaskContainer() {
#ifndef TS_SERIAL
    bucket_->group_.Wait();
#endif
}

/**
 * @brief Begins collecting tasks for the next batch.
 */
void AsyncTaskContainer::CommitBegin() {
}

/**
 * @brief Adds a work item to the current batch.
 * @param task Callable to run.
 */
void AsyncTaskContainer::CommitTask(std::function<void()> task) {
    if (!task) {
        return;
    }
    auto execute = [task = std::move(task), bucket = bucket_]() {
        try {
            task();
        } catch (...) {
            std::lock_guard lock(bucket->mutex_);
            if (!bucket->error_) {
                bucket->error_ = std::current_exception();
            }
        }
        bucket->finish_count_.fetch_add(1, std::memory_order_release);
    };
    ++all_tasks_count_;
#ifdef TS_SERIAL
    execute();
#else
    try {
        bucket_->group_.Run(std::move(execute));
    } catch (...) {
        --all_tasks_count_;
        throw;
    }
#endif
}

/**
 * @brief Closes the batch and schedules the collected work.
 */
void AsyncTaskContainer::CommitEnd() {
}

/**
 * @brief Reports the number of all tasks.
 * @return Number of all tasks in the active range.
 */
size_t AsyncTaskContainer::AllTasksCount() const {
    return all_tasks_count_.load();
}

/**
 * @brief Reports the number of current finish tasks.
 * @return Number of current finish tasks in the active range.
 */
size_t AsyncTaskContainer::CurrentFinishTasksCount() {
    return bucket_->finish_count_.load(std::memory_order_acquire);
}

/**
 * @brief Tests whether the async task container is all finish.
 * @return True when the async task container is all finish.
 */
bool AsyncTaskContainer::IsAllFinish() {
    return CurrentFinishTasksCount() == AllTasksCount();
}

/**
 * @brief Waits for all tasks in the batch and propagates worker failures.
 */
void AsyncTaskContainer::WaitAllFinish() {
#ifndef TS_SERIAL
    bucket_->group_.Wait();
#endif
    std::lock_guard lock(bucket_->mutex_);
    if (bucket_->error_) {
        std::rethrow_exception(std::exchange(bucket_->error_, {}));
    }
}
}
