/**
 * @file async-task.cc
 * @brief Retains submitted callbacks independently of their joining handles.
 */

#include "async-task.h"

namespace XOS::TS::Base {

/**
 * @brief Initializes the async task from the supplied parameters.
 * @param callback Callback.
 */
AsyncTask::AsyncTask(std::function<void()> callback) {
    if (!callback) {
        return;
    }
    auto task = std::make_shared<std::packaged_task<void()>>(std::move(callback));
    result_   = task->get_future();
    SubmitTask([task]() { (*task)(); });
}

/**
 * @brief Submits the supplied work for execution.
 * @param task Callable to run.
 */
void AsyncTask::Commit(std::function<void()> task) {
    if (!task) {
        return;
    }
    auto detached = std::make_shared<std::packaged_task<void()>>(std::move(task));
    SubmitTask([detached] { (*detached)(); });
}
}
