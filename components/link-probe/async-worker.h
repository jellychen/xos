/**
 * @file async-worker.h
 * @brief Submits diagnostic jobs to reusable background workers.
 */

#ifndef XOS_LINK_PROBE_ASYNC_WORKER_H
#define XOS_LINK_PROBE_ASYNC_WORKER_H

#include "result.h"

#include <common/thread/stop-token.h>

#include <cstddef>
#include <functional>
#include <future>
#include <optional>

namespace XOS::LinkProbe::Detail {

/**
 * @brief A diagnostic that observes the worker's shutdown token.
 */
using DiagnosticJob = std::function<Result(XOS::Common::StopToken)>;

/**
 * @brief Upper bound on active workers for the process.
 */
inline constexpr unsigned kDiagnosticWorkers = 4;

/**
 * @brief Maximum number of queued requests in addition to the active workers.
 */
inline constexpr std::size_t kDiagnosticQueueLimit = 256;

/**
 * @brief Queue a diagnostic for one of the shared workers.
 * @param job Owned diagnostic invocation.
 * @param stop Caller cancellation while the invocation is queued.
 * @return Future that can be released independently of the job.
 * @throws std::system_error If the workers cannot be started.
 * @throws std::bad_alloc If the job cannot be queued.
 */
[[nodiscard]] std::future<Result> QueueDiagnostic(
    DiagnosticJob          job,
    XOS::Common::StopToken stop = {});

/**
 * @brief Reserve an available worker without queueing behind another diagnostic.
 * @param job Owned diagnostic invocation.
 * @return Empty on admission, or the status that prevented admission.
 */
[[nodiscard]] std::optional<Status> TryStartDiagnostic(DiagnosticJob job);

/**
 * @brief Admit an immediate diagnostic after its platform backend has initialized.
 * @param job Owned diagnostic invocation.
 * @return True when the pool can run the job without waiting for another diagnostic.
 */
[[nodiscard]] bool TryQueueDiagnostic(DiagnosticJob job);

}  // namespace XOS::LinkProbe::Detail

#endif  // XOS_LINK_PROBE_ASYNC_WORKER_H
