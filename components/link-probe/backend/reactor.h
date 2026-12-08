/**
 * @file backend/reactor.h
 * @brief Schedules resolved diagnostics on a shared readiness loop.
 */

#ifndef XOS_LINK_PROBE_BACKEND_REACTOR_H
#define XOS_LINK_PROBE_BACKEND_REACTOR_H

#include "../async-worker.h"
#include "host-resolution.h"
#include "io-task.h"
#include "io-wait.h"

#include <memory>

namespace XOS::LinkProbe::Detail {

/**
 * @brief Run probes in hop order and suspend whenever the socket needs to wait.
 * @param address Resolved destination.
 * @param options Validated diagnostic settings.
 * @param stop Stop token observed between probes.
 * @param wait Readiness interest owned by the execution loop.
 * @param deadline Absolute deadline shared by every probe in this diagnostic.
 * @return Coroutine providing the completed or partial diagnostic.
 */
[[nodiscard]] IoTask<Result> ProbeResolved(
    Address                address,
    Options                options,
    XOS::Common::StopToken stop,
    IoWait&                wait,
    Clock::time_point      deadline = Clock::time_point::max());

/**
 * @brief Identify a completion callback so reentrant synchronous calls cannot deadlock.
 * @return True on the reactor thread.
 */
[[nodiscard]] bool IsReactorThread() noexcept;

/**
 * @brief Close admission before the asynchronous resolver drains its native callbacks.
 */
void CloseReactorAdmission() noexcept;

/**
 * @brief Submit one resolved diagnostic.
 * @param address Resolved destination.
 * @param options Validated diagnostic settings.
 * @param stop Caller cancellation.
 * @param completion Handler called when the diagnostic retires.
 * @param immediate True when the operation needs an available active slot.
 * @param deadline Absolute diagnostic deadline or the maximum time point.
 * @return Empty on admission or the status that prevented admission.
 */
[[nodiscard]] std::optional<Status> QueueProbe(
    const Address&         address,
    const Options&         options,
    XOS::Common::StopToken stop,
    DiagnosticCompletion   completion,
    bool                   immediate,
    Clock::time_point      deadline);

/**
 * @brief Admit a diagnostic awaiting address resolution without reserving a native I/O slot.
 * @param resolution Owned lookup state shared with the name service.
 * @param options Validated diagnostic settings.
 * @param stop Caller cancellation.
 * @param completion Handler called when the diagnostic retires.
 * @param immediate True when submission requires spare I/O capacity.
 * @param deadline Absolute diagnostic deadline or the maximum time point.
 * @return Empty on admission or the rejection status.
 */
[[nodiscard]] std::optional<Status> QueueHostProbe(
    const std::shared_ptr<HostResolution>& resolution,
    const Options&                         options,
    XOS::Common::StopToken                 stop,
    DiagnosticCompletion                   completion,
    bool                                   immediate,
    Clock::time_point                      deadline);

/**
 * @brief Deliver the finished lookup to the readiness loop.
 * @param resolution Lookup state whose address was set before publication.
 * @param result Resolver outcome.
 * @param failure Exception raised by the resolver, if any.
 */
void PublishHostResolution(
    HostResolution&    resolution,
    Result&&           result,
    std::exception_ptr failure = {}) noexcept;

}  // namespace XOS::LinkProbe::Detail

#endif  // XOS_LINK_PROBE_BACKEND_REACTOR_H
