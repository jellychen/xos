/**
 * @file link-probe.cc
 * @brief Runs a diagnostic against the selected backend and preserves completed samples.
 */

#include "link-probe.h"

#include "async-worker.h"
#include "system-support.h"

#if defined(XOS_LINK_PROBE_NATIVE)
#include "backend/echo-socket.h"
#include "backend/reactor.h"
#endif

#include <algorithm>
#include <memory>
#include <string>
#include <utility>

namespace XOS::LinkProbe {
namespace {

/**
 * @brief Validate options before starting the resolver or opening any sockets.
 * @param host Borrowed destination.
 * @param options Diagnostic settings.
 * @return True when the input can be used for the chosen operation.
 */
bool IsValid(std::string_view host, const Options& options) noexcept {
    // A NUL would truncate the text passed to the native resolver.
    if (host.empty() || host.find('\0') != std::string_view::npos || options.count_ < 1 ||
        options.count_ > 255 || options.timeout_.count() < 1 || options.timeout_.count() > 60000 ||
        (options.family_ != AddressFamily::ANY && options.family_ != AddressFamily::IPV4 &&
         options.family_ != AddressFamily::IPV6)) {
        return false;
    }
    switch (options.mode_) {
    case Mode::PING: return true;
    case Mode::TRACE:
        return options.first_hop_ >= 1 && options.first_hop_ <= options.max_hops_ &&
               options.max_hops_ <= 255;
    case Mode::TCP_CONNECT: return options.port_ != 0;
    }
    return false;
}

/**
 * @brief Create an already-completed asynchronous result for local outcomes.
 * @param result Owned diagnostic outcome.
 * @return Ready future with the supplied result.
 */
ProbeFuture MakeReady(Result&& result) {
#if XOS_LINK_PROBE_READY_ONLY
    return ProbeFuture(std::move(result));
#else
    std::promise<Result> completion;
    completion.set_value(std::move(result));
    return completion.get_future();
#endif
}

}  // namespace

#if defined(XOS_LINK_PROBE_NATIVE)
/**
 * @brief Collect probe responses in hop order while yielding for network I/O.
 * @param address Resolved unicast destination.
 * @param options Validated diagnostic settings.
 * @param stop Cancellation token.
 * @param wait Readiness interest owned by the execution loop.
 * @param deadline Absolute deadline shared by all samples.
 * @return Coroutine with the completed or partial diagnostic.
 */
Detail::IoTask<Result> Detail::ProbeResolved(
    Address           address,
    Options           options,
    StopToken         stop,
    IoWait&           wait,
    Clock::time_point deadline) {
    if (stop.stop_requested()) {
        co_return Result{.status_ = Status::CANCELLED};
    }

    // A direct probe leaves the socket's default hop limit in effect.
    const bool tracing = options.mode_ == Mode::TRACE;
    const int  first   = tracing ? options.first_hop_ : 0;
    const int  last    = tracing ? options.max_hops_ : 0;
    Result     result{
            .status_      = tracing ? Status::MAX_HOPS : Status::TIMEOUT,
            .destination_ = Detail::FormatAddress(address),
    };

    // Reserve modest storage for the common case while avoiding an allocation for each sample.
    result.hops_.reserve(tracing ? 8 : 1);
    Detail::EchoSocket icmp;
    for (int limit = first; limit <= last; ++limit) {
        // Keep the highest-priority reply at this hop to decide whether to advance.
        Status best      = Status::TIMEOUT;
        int    bestError = 0;
        for (int index = 0; index < options.count_; ++index) {
            if (stop.stop_requested()) {
                result.status_ = Status::CANCELLED;
                co_return result;
            }

            const auto now = Clock::now();
            if (now >= deadline) {
                result.status_ = Status::TIMEOUT;
                co_return result;
            }
            const auto probeDeadline = std::min(deadline, now + options.timeout_);
            Sample     sample;
            if (options.mode_ == Mode::TCP_CONNECT) {
                sample = co_await ConnectTcp(address, probeDeadline, stop, wait);
            } else {
                sample = co_await icmp.Send(address, limit, probeDeadline, stop, wait);
            }
            if (sample.status_ != Status::TIMEOUT && sample.status_ != Status::HOP_LIMIT &&
                !sample.rtt_) {
                result.status_       = sample.status_;
                result.native_error_ = sample.native_error_;
                co_return result;
            }
            if (sample.status_ == Status::REACHED ||
                (best != Status::REACHED &&
                 (sample.status_ == Status::REFUSED || sample.status_ == Status::UNREACHABLE)) ||
                (best == Status::TIMEOUT &&
                 (sample.status_ == Status::HOP_LIMIT || sample.native_error_ != 0))) {
                best      = sample.status_;
                bestError = sample.native_error_;
            }
            if (index == 0) {
                result.hops_.push_back({.hop_limit_ = limit});
                result.hops_.back().samples_.reserve(options.count_);
            }
            // Direct connections and verified Echo replies can share the resolved display address.
            if (sample.rtt_ && sample.address_.empty() &&
                (sample.status_ == Status::REACHED || sample.status_ == Status::REFUSED)) {
                sample.address_ = result.destination_;
            }
            const bool deadlineExpired =
                sample.status_ == Status::TIMEOUT && Clock::now() >= deadline;
            result.hops_.back().samples_.push_back(std::move(sample));
            if (deadlineExpired) {
                result.status_ = Status::TIMEOUT;
                co_return result;
            }
        }

        if (!tracing || best == Status::REACHED || best == Status::UNREACHABLE) {
            result.status_       = best;
            result.native_error_ = bestError;
            break;
        }
    }
    co_return result;
}
#endif

/**
 * @brief Report whether the selected build includes native network diagnostics.
 * @return True when the native backend is compiled.
 */
bool IsSupported() noexcept {
    return IsCurrentSystemSupported() != SystemSupport::UNSUPPORTED;
}

/**
 * @brief Wait for a diagnostic driven by the native reactor.
 * @param host Borrowed destination.
 * @param options Borrowed bounds and operation.
 * @param stop Cancellation token.
 * @return Complete or partial result.
 * @throws std::bad_alloc If input or result storage cannot be allocated.
 */
Result Run(std::string_view host, const Options& options, StopToken stop) {
#if defined(XOS_LINK_PROBE_NATIVE)
    if (Detail::IsReactorThread()) {
        return {.status_ = Status::BUSY};
    }
#endif
    return RunAsync(host, options, stop).get();
}

/**
 * @brief Queue an asynchronous diagnostic with owned inputs.
 * @param host Destination copied before dispatch.
 * @param options Diagnostic settings copied before dispatch.
 * @param stop Cancellation token observed by the reactor.
 * @return Future completed by the reactor or ready with a validation result.
 * @throws std::system_error If the native reactor cannot start.
 * @throws std::bad_alloc If input or queue storage cannot be allocated.
 */
ProbeFuture RunAsync(std::string_view host, const Options& options, StopToken stop) {
    if (!IsValid(host, options)) {
        return MakeReady({.status_ = Status::INVALID_ARGUMENT});
    }
    if (stop.stop_requested()) {
        return MakeReady({.status_ = Status::CANCELLED});
    }

#if defined(XOS_LINK_PROBE_NATIVE)
    const auto completion = std::make_shared<std::promise<Result>>();
    auto       result     = completion->get_future();
    if (const auto rejected = Detail::TrySubmitProbe(
            host, options, stop, [completion](Result&& probe, std::exception_ptr failure) {
                if (failure) {
                    completion->set_exception(std::move(failure));
                } else {
                    completion->set_value(std::move(probe));
                }
            })) {
        completion->set_value(Result{.status_ = *rejected});
    }
    return result;
#else
    return MakeReady({.status_ = Status::UNSUPPORTED});
#endif
}

/**
 * @brief Submit a probe without tying up a worker while network I/O is pending.
 * @param host Borrowed address or hostname, copied when resolution is needed.
 * @param options Validated diagnostic settings.
 * @param stop Cancellation token.
 * @param completion Consumes the completed probe result.
 * @param immediate Require an available reactor slot.
 * @param deadline Absolute deadline for name resolution and all probes.
 * @return Empty on successful admission, or the immediate failure status.
 */
std::optional<Status> Detail::TrySubmitProbe(
    std::string_view                      host,
    const Options&                        options,
    StopToken                             stop,
    DiagnosticCompletion                  completion,
    bool                                  immediate,
    std::chrono::steady_clock::time_point deadline) {
    if (!IsValid(host, options)) {
        return Status::INVALID_ARGUMENT;
    }
    if (stop.stop_requested()) {
        return Status::CANCELLED;
    }
#if defined(XOS_LINK_PROBE_NATIVE)
    if (const int error = StartNetwork(); error != 0) {
        return SocketError(error).status_;
    }

    auto    target = std::string(host);
    Address address;
    auto    numeric       = options;
    numeric.numeric_only_ = true;
    const int error       = Resolve(target.c_str(), numeric, address);
    if (error == 0) {
        return QueueProbe(address, options, stop, std::move(completion), immediate, deadline);
    }
    if (options.numeric_only_) {
        completion(Result{.status_ = Status::RESOLUTION_FAILED, .native_error_ = error}, {});
        return {};
    }

    // The reactor owns the deadline even if the asynchronous DNS query is still in flight.
    const auto resolution = std::make_shared<HostResolution>();
    if (const auto rejected =
            QueueHostProbe(resolution, options, stop, std::move(completion), immediate, deadline)) {
        return rejected;
    }

    if (deadline <= Clock::now()) {
        PublishHostResolution(*resolution, Result{.status_ = Status::TIMEOUT});
        return {};
    }
    try {
        if (!resolution->stop_.stop_requested()) {
            StartHostResolution(resolution, std::move(target), options);
        }
    } catch (...) {
        PublishHostResolution(
            *resolution, Result{.status_ = Status::SYSTEM_ERROR}, std::current_exception());
    }
    return {};

#else
    (void)completion;
    (void)immediate;
    (void)deadline;
    return Status::UNSUPPORTED;
#endif
}

}  // namespace XOS::LinkProbe
