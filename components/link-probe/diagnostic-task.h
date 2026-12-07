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
     */
    explicit DiagnosticTask(DiagnosticJob&& job) : job_(std::move(job)) {
    }

    /**
     * @brief Owned invocation and its single completion channel.
     */
    DiagnosticJob        job_;
    std::promise<Result> result_;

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
