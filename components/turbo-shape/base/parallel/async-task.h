/**
 * @file async-task.h
 * @brief Move-only task handle supporting joined work and detached submission.
 */

#ifndef TS_BASE_PARALLEL_ASYNC_TASK_H
#define TS_BASE_PARALLEL_ASYNC_TASK_H

#include "parallel.h"

#include <functional>
#include <future>
#include <utility>

namespace XOS::TS::Base {

/**
 * @brief Owns a completion signal. Detached work owns its captures until completion.
 */
class AsyncTask final {
public:

    /**
     * @brief Initializes the async task with its default state.
     */
    AsyncTask() = default;

    /**
     * @brief Initializes the async task from the supplied parameters.
     * @param callback Callback.
     */
    explicit AsyncTask(std::function<void()> callback);

    /**
     * @brief Transfers the async task state from another instance.
     * @param other Instance whose contents can be moved.
     */
    AsyncTask(AsyncTask&& other) noexcept = default;

    /**
     * @brief Replaces the current state by moving from the source instance.
     * @param other Source instance whose state is moved.
     * @return Reference to the updated instance.
     */
    AsyncTask& operator=(AsyncTask&& other) noexcept = default;

    /**
     * @brief Submits the supplied work for execution.
     * @param task Callable to run.
     */
    static void Commit(std::function<void()> task);

    /**
     * @brief Checks whether this handle still owns a task that can be joined.
     * @return True while the task can still be joined.
     */
    [[nodiscard]] bool joinable() const noexcept {
        return result_.valid();
    }

    /**
     * @brief Waits for the associated work to finish.
     */
    void join() {
        if (result_.valid()) {
            result_.get();
        }
    }

    /**
     * @brief Releases the completion handle without waiting for the task.
     */
    void detach() noexcept {
        result_ = std::future<void>();
    }

private:

    /**
     * @brief Result.
     */
    std::future<void> result_;
};
}

#endif
