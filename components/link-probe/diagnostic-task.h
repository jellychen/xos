/**
 * @file diagnostic-task.h
 * @brief Tracks an asynchronous diagnostic until a worker or cancellation claims it.
 */

#ifndef XOS_LINK_PROBE_DIAGNOSTIC_TASK_H
#define XOS_LINK_PROBE_DIAGNOSTIC_TASK_H

#include "async-worker.h"

#include <functional>
#include <list>
#include <memory>
#include <optional>
#include <utility>

namespace XOS::LinkProbe::Detail {

struct DiagnosticTask;
using DiagnosticQueue = std::list<std::shared_ptr<DiagnosticTask>>;

/**
 * @brief Owns a job, its result, and its position in the cancellable queue.
 */
struct DiagnosticTask {
    /**
     * @brief Take ownership of a diagnostic invocation.
     * @param job Invocation to run if a worker claims this task.
     * @param completion Owned handler, or empty for a future-only submission.
     */
    explicit DiagnosticTask(DiagnosticJob&& job, DiagnosticCompletion&& completion = {})
        : job_(std::move(job)),
          result_(completion ? std::nullopt : std::optional<std::promise<Result>>(std::in_place)),
          completion_(std::move(completion)) {
    }

    /**
     * @brief Publish a result or failure after releasing the queue or worker slot.
     * @param result Diagnostic result to forward to the observer or future.
     * @param failure Exception raised by the invocation, if any.
     */
    void Complete(Result&& result, std::exception_ptr failure = {}) {
        if (completion_) {
            completion_(result, std::move(failure));
        } else if (failure) {
            result_->set_exception(std::move(failure));
        } else {
            result_->set_value(std::move(result));
        }
    }

    /**
     * @brief Owned invocation and the selected completion channel.
     */
    DiagnosticJob                       job_;
    std::optional<std::promise<Result>> result_;
    DiagnosticCompletion                completion_;

    /**
     * @brief Queue membership and completion ownership, guarded by the queue mutex.
     */
    std::optional<DiagnosticQueue::iterator> position_;
    bool                                     claimed_ = false;

    /**
     * @brief Unregisters the caller's pending cancellation when the task leaves the queue.
     */
    std::optional<XOS::Common::StopCallback<std::function<void()>>> on_stop_;
};

}  // namespace XOS::LinkProbe::Detail

#endif  // XOS_LINK_PROBE_DIAGNOSTIC_TASK_H
