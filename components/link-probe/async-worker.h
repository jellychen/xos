/**
 * @file async-worker.h
 * @brief Shares probe admission and completion contracts with compatibility callers.
 */

#ifndef XOS_LINK_PROBE_ASYNC_WORKER_H
#define XOS_LINK_PROBE_ASYNC_WORKER_H

#include "result.h"
#include "options.h"

#include <common/thread/stop-token.h>

#include <cstddef>
#include <exception>
#include <functional>
#include <future>
#include <optional>
#include <string_view>

namespace XOS::LinkProbe::Detail {

/**
 * @brief Internal completion handler invoked after the reactor slot is returned.
 * @details The handler runs on the reactor for admitted operations and must be nonblocking and
 * nonthrowing.
 */
using DiagnosticCompletion = std::function<void(Result&&, std::exception_ptr)>;

/**
 * @brief Submit a diagnostic to the readiness loop, resolving hostnames when required.
 * @param host Borrowed hostname or address copied before dispatch.
 * @param options Probe settings.
 * @param stop Caller cancellation token.
 * @param completion Non-throwing terminal handler.
 * @param immediate Whether to require an immediately available active slot.
 * @param deadline Absolute deadline for resolution and all probe samples.
 * @return Empty on admission or the reason admission failed.
 */
[[nodiscard]] std::optional<Status> TrySubmitProbe(
    std::string_view                      host,
    const Options&                        options,
    XOS::Common::StopToken                stop,
    DiagnosticCompletion                  completion,
    bool                                  immediate = false,
    std::chrono::steady_clock::time_point deadline  = std::chrono::steady_clock::time_point::max());

/**
 * @brief Maximum number of queued requests in addition to the active probe slots.
 */
inline constexpr std::size_t kDiagnosticQueueLimit = 256;

}  // namespace XOS::LinkProbe::Detail

#endif  // XOS_LINK_PROBE_ASYNC_WORKER_H
