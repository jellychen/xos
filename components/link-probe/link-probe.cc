/**
 * @file link-probe.cc
 * @brief Runs a diagnostic against the selected backend and preserves completed samples.
 */

#include "link-probe.h"

#include "async-worker.h"
#include "system-support.h"

#if defined(XOS_LINK_PROBE_NATIVE)
#include "backend/echo-socket.h"
#endif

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
std::future<Result> MakeReady(Result&& result) {
    std::promise<Result> completion;
    completion.set_value(std::move(result));
    return completion.get_future();
}

#if defined(XOS_LINK_PROBE_NATIVE)
/**
 * @brief Resolve a validated input and collect samples in hop order.
 * @param host Validated, NUL-terminated destination.
 * @param options Validated diagnostic settings.
 * @param stop Cancellation token.
 * @return Completed diagnostic or partial result on interruption.
 */
Result RunValidated(const std::string& host, const Options& options, XOS::Common::StopToken stop) {
    if (stop.stop_requested()) {
        return {.status_ = Status::CANCELLED};
    }

    // System DNS is outside the per-probe deadline.
    if (const int error = Detail::StartNetwork(); error != 0) {
        return {.status_ = Detail::SocketError(error).status_, .native_error_ = error};
    }
    Detail::Address address;
    const int       error = Detail::Resolve(host.c_str(), options, address);
    if (stop.stop_requested()) {
        return {.status_ = Status::CANCELLED};
    }
    if (error != 0) {
        return {.status_ = Status::RESOLUTION_FAILED, .native_error_ = error};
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
                return result;
            }

            auto sample = options.mode_ == Mode::TCP_CONNECT
                              ? Detail::ConnectTcp(address, options.timeout_, stop)
                              : icmp.Send(address, limit, options.timeout_, stop);
            if (sample.status_ != Status::TIMEOUT && sample.status_ != Status::HOP_LIMIT &&
                !sample.rtt_) {
                result.status_       = sample.status_;
                result.native_error_ = sample.native_error_;
                return result;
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
            result.hops_.back().samples_.push_back(std::move(sample));
        }

        if (!tracing || best == Status::REACHED || best == Status::UNREACHABLE) {
            result.status_       = best;
            result.native_error_ = bestError;
            break;
        }
    }
    return result;
}
#endif

}  // namespace

/**
 * @brief Report whether the selected build includes native network diagnostics.
 * @return True when the native backend is compiled.
 */
bool IsSupported() noexcept {
    return IsCurrentSystemSupported() != SystemSupport::UNSUPPORTED;
}

/**
 * @brief Run a diagnostic in the caller's thread.
 * @param host Borrowed destination.
 * @param options Borrowed bounds and operation.
 * @param stop Cancellation token.
 * @return Complete or partial result.
 * @throws std::bad_alloc If input or result storage cannot be allocated.
 */
Result Run(std::string_view host, const Options& options, XOS::Common::StopToken stop) {
    if (!IsValid(host, options)) {
        return {.status_ = Status::INVALID_ARGUMENT};
    }
    if (stop.stop_requested()) {
        return {.status_ = Status::CANCELLED};
    }
#if defined(XOS_LINK_PROBE_NATIVE)
    return RunValidated(std::string(host), options, stop);
#else
    return {};
#endif
}

/**
 * @brief Queue an asynchronous diagnostic with owned inputs.
 * @param host Destination copied before dispatch.
 * @param options Diagnostic settings copied before dispatch.
 * @param stop Cancellation token shared with the worker.
 * @return Future completed by a shared worker or ready with a validation result.
 * @throws std::system_error If the workers cannot be started.
 * @throws std::bad_alloc If input or queue storage cannot be allocated.
 */
std::future<Result>
RunAsync(std::string_view host, const Options& options, XOS::Common::StopToken stop) {
    if (!IsValid(host, options)) {
        return MakeReady({.status_ = Status::INVALID_ARGUMENT});
    }
    if (stop.stop_requested()) {
        return MakeReady({.status_ = Status::CANCELLED});
    }

#if defined(XOS_LINK_PROBE_NATIVE)
#if defined(_WIN32)
    // Initialize Winsock first so the worker pool is stopped before Winsock is released.
    if (const int error = Detail::StartNetwork(); error != 0) {
        return MakeReady({.status_ = Detail::SocketError(error).status_, .native_error_ = error});
    }
#endif
    return Detail::QueueDiagnostic(
        [target = std::string(host), options, stop](XOS::Common::StopToken shutdown) {
            if (!stop.stop_possible()) {
                return RunValidated(target, options, shutdown);
            }

            // Either the caller or process shutdown can end the same in-flight diagnostic.
            XOS::Common::StopSource combined;
            const auto              cancel = [&combined]() noexcept { combined.request_stop(); };
            const XOS::Common::StopCallback<decltype(cancel)> callerStop(stop, cancel);
            const XOS::Common::StopCallback<decltype(cancel)> workerStop(shutdown, cancel);
            return RunValidated(target, options, combined.get_token());
        },
        stop);
#else
    return MakeReady({.status_ = Status::UNSUPPORTED});
#endif
}

/**
 * @brief Initialize the platform and schedule a diagnostic without waiting for admission.
 * @param job Owned diagnostic invocation.
 * @param completion Owned handler called after an admitted job leaves the worker.
 * @return Empty on admission, or the status that prevented admission.
 */
std::optional<Status> Detail::TryStartDiagnostic(
    DiagnosticJob        job,
    DiagnosticCompletion completion) {
#if defined(XOS_LINK_PROBE_NATIVE)
#if defined(_WIN32)
    // Keep Winsock alive until the shared pool is joined during process shutdown.
    if (const int error = StartNetwork(); error != 0) {
        return SocketError(error).status_;
    }
#endif
    if (TryQueueDiagnostic(std::move(job), std::move(completion))) {
        return std::nullopt;
    }
    return Status::BUSY;
#else
    return Status::UNSUPPORTED;
#endif
}

}  // namespace XOS::LinkProbe
