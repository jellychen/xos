/**
 * @file ping-client.cc
 * @brief Routes reachability probes through the existing HTTP and ICMP schedulers.
 */

#include "ping-client.h"
#include "pending-ping.h"
#include "../http/client.h"

#include <common/strings/ascii.h>
#include <link-probe/async-worker.h>
#include <link-probe/link-probe.h>

#include <exception>
#include <stdexcept>
#include <string>
#include <utility>

#ifdef __APPLE__
#include <TargetConditionals.h>
#endif

namespace Net {
namespace {

using Clock = std::chrono::steady_clock;
using namespace std::chrono_literals;

// watchOS provides URLSession for HTTP but does not permit BSD sockets for ICMP.
#if defined(__APPLE__) && TARGET_OS_WATCH
constexpr bool kSupportsIcmpSockets = false;
#else
constexpr bool kSupportsIcmpSockets = true;
#endif

/**
 * @brief Map diagnostic outcomes into the public reachability states.
 * @param status Outcome from the ICMP backend or its scheduler.
 * @return Corresponding ping outcome.
 */
PingStatus Classify(XOS::LinkProbe::Status status) noexcept {
    using XOS::LinkProbe::Status;
    switch (status) {
    case Status::REACHED:           return PingStatus::REACHABLE;
    case Status::TIMEOUT:           return PingStatus::TIMEOUT;
    case Status::CANCELLED:         return PingStatus::CANCELLED;
    case Status::BUSY:              return PingStatus::BUSY;
    case Status::INVALID_ARGUMENT:
    case Status::RESOLUTION_FAILED: return PingStatus::INVALID_TARGET;
    case Status::UNREACHABLE:
    case Status::REFUSED:
    case Status::HOP_LIMIT:         return PingStatus::UNREACHABLE;
    default:                        return PingStatus::UNAVAILABLE;
    }
}

/**
 * @brief Map an HTTP error into the public reachability states.
 * @param kind Error category from the HTTP client.
 * @return Corresponding ping outcome.
 */
PingStatus Classify(ErrorKind kind) noexcept {
    switch (kind) {
    case ErrorKind::TIMEOUT:         return PingStatus::TIMEOUT;
    case ErrorKind::CANCELLED:       return PingStatus::CANCELLED;
    case ErrorKind::INVALID_REQUEST: return PingStatus::INVALID_TARGET;
    case ErrorKind::BACKPRESSURE:    return PingStatus::BUSY;
    case ErrorKind::TRANSPORT:       return PingStatus::UNREACHABLE;
    default:                         return PingStatus::UNAVAILABLE;
    }
}

/**
 * @brief Publish an HTTP outcome, preserving failures outside the probe's status vocabulary.
 * @param pending Borrowed completion state owned by the submitting backend.
 * @param status HTTP status, or zero if unavailable.
 * @param failure Exception from submission or the HTTP operation, if any.
 */
void CompleteHttp(Detail::PendingPing& pending, long status, std::exception_ptr failure) {
    if (!failure) {
        pending.Complete(status > 0 ? PingStatus::REACHABLE : PingStatus::UNREACHABLE, status);
        return;
    }
    try {
        std::rethrow_exception(failure);
    } catch (const Error& error) {
        pending.Complete(Classify(error.Kind()));
    } catch (const std::invalid_argument&) {
        pending.Complete(PingStatus::INVALID_TARGET);
    } catch (...) {
        pending.Fail(std::move(failure));
    }
}

/**
 * @brief Submit one numeric Echo probe through an available Link Probe worker.
 * @param target Borrowed IP literal, copied for asynchronous execution.
 * @param timeout Maximum elapsed time from operation creation.
 * @param stop Token for closing the submitting client.
 * @param pending Completion state retained while the diagnostic is outstanding.
 * @throws std::exception If the diagnostic cannot be submitted.
 */
void StartIcmp(
    std::string_view                            target,
    std::chrono::milliseconds                   timeout,
    StopToken                                   stop,
    const std::shared_ptr<Detail::PendingPing>& pending) {
    if (target.size() > 255) {
        pending->Complete(PingStatus::INVALID_TARGET);
        return;
    }
    if (!kSupportsIcmpSockets) {
        pending->Complete(PingStatus::UNAVAILABLE);
        return;
    }

    // Reserve a worker instead of leaving a short ping behind a longer trace.
    const auto rejection = XOS::LinkProbe::Detail::TryStartDiagnostic(
        [pending, stop, address = std::string(target), timeout](StopToken shutdown) {
            using namespace XOS::LinkProbe;
            try {
                const auto remaining = std::chrono::ceil<std::chrono::milliseconds>(
                    pending->GetStartTime() + timeout - Clock::now());
                if (remaining <= 0ms) {
                    pending->Complete(PingStatus::TIMEOUT);
                    return Result{.status_ = Status::TIMEOUT};
                }

                // Wake the native operation when either the client or the shared pool closes.
                StopSource combined;
                const auto cancel = [&combined]() noexcept { combined.request_stop(); };
                const StopCallback<decltype(cancel)> callerStop(stop, cancel);
                const StopCallback<decltype(cancel)> workerStop(shutdown, cancel);
                auto                                 result =
                    Run(address,
                        {.count_ = 1, .timeout_ = remaining, .numeric_only_ = true},
                        combined.get_token());
                pending->Complete(Classify(result.status_));
                return result;
            } catch (...) {
                pending->Fail(std::current_exception());
                return Result{.status_ = Status::SYSTEM_ERROR};
            }
        });
    if (rejection) {
        pending->Complete(Classify(*rejection));
    }
}

}  // namespace

/**
 * @brief Holds one reused HTTP session and the source that cancels this client's probes.
 */
class PingClient::Impl {
public:

    /**
     * @brief Configure HEAD probes with optional private trust.
     * @param caFile PEM trust bundle, or empty for system trust.
     * @throws Error If the HTTP session cannot be initialized.
     * @throws std::bad_alloc If the session or cancellation state cannot be allocated.
     */
    explicit Impl(const std::filesystem::path& caFile)
        : http_(
              {.follow_redirects_        = false,
               .throw_on_http_error_     = false,
               .ca_file_                 = caFile,
               .max_response_body_bytes_ = 0}) {
    }

    /**
     * @brief Source observed by every outstanding probe.
     */
    StopSource stop_;

    /**
     * @brief Shared HTTP session for header-only reachability checks.
     */
    Client http_;
};

/**
 * @brief Create the reusable session and cancellation owner.
 * @param caFile Optional PEM trust bundle. An empty path uses system trust.
 * @throws Error If the HTTP session cannot be initialized.
 * @throws std::bad_alloc If the session or cancellation state cannot be allocated.
 */
PingClient::PingClient(const std::filesystem::path& caFile)
    : impl_(std::make_unique<Impl>(caFile)) {
}

/**
 * @brief Release the session after asking outstanding probes to cancel.
 */
PingClient::~PingClient() {
    Close();
}

/**
 * @brief Cancel unfinished probes and prevent subsequent network work.
 */
void PingClient::Close() noexcept {
    impl_->stop_.request_stop();
}

/**
 * @brief Wait for the result of one submitted probe.
 * @param target Borrowed IP literal or HTTP(S) URL.
 * @param timeout Per-probe deadline from 1 ms through 60 seconds.
 * @return Completed reachability result.
 * @throws std::exception If submission or the asynchronous probe raises an exception.
 */
PingResult PingClient::Ping(std::string_view target, std::chrono::milliseconds timeout) {
    return PingAsync(target, timeout).get();
}

/**
 * @brief Start a probe with a result-only future.
 * @param target Borrowed IP literal or HTTP(S) URL.
 * @param timeout Per-probe deadline from 1 ms through 60 seconds.
 * @return Future that releases without waiting for the probe.
 * @throws std::bad_alloc If completion cannot be allocated.
 */
std::future<PingResult> PingClient::PingAsync(
    std::string_view          target,
    std::chrono::milliseconds timeout) {
    auto pending = std::make_shared<Detail::PendingPing>(impl_->stop_.get_token());
    auto result  = pending->GetFuture();
    Submit(target, timeout, pending);
    return result;
}

/**
 * @brief Start a probe and deliver its result to the supplied handler.
 * @param target Borrowed IP literal or HTTP(S) URL.
 * @param callback Owned result handler.
 * @param timeout Per-probe deadline from 1 ms through 60 seconds.
 * @return Future completed after dispatch or carrying the probe or callback exception.
 * @throws std::invalid_argument If the callback is empty.
 * @throws std::bad_alloc If dispatch state cannot be allocated.
 */
std::future<void> PingClient::PingAsync(
    std::string_view          target,
    PingCallback              callback,
    std::chrono::milliseconds timeout) {
    if (!callback) {
        throw std::invalid_argument("Ping callback must not be empty");
    }
    const auto delivery = std::make_shared<Detail::PendingPing::Delivery>(std::move(callback));
    auto       result   = delivery->promise_.get_future();
    const auto pending  = std::make_shared<Detail::PendingPing>(impl_->stop_.get_token(), delivery);
    Submit(target, timeout, pending);
    return result;
}

/**
 * @brief Select the transport and attach the operation to its existing scheduler.
 * @param target Borrowed IP literal or HTTP(S) URL.
 * @param timeout Per-probe deadline from 1 ms through 60 seconds.
 * @param pending Completion state retained by the backend until it settles.
 */
void PingClient::Submit(
    std::string_view                            target,
    std::chrono::milliseconds                   timeout,
    const std::shared_ptr<Detail::PendingPing>& pending) {
    // A closed client already publishes CANCELLED through the completion registration.
    const auto stop = impl_->stop_.get_token();
    if (stop.stop_requested()) {
        return;
    }
    if (timeout < 1ms || timeout > 60s || target.empty() ||
        target.find('\0') != std::string_view::npos) {
        pending->Complete(PingStatus::INVALID_TARGET);
        return;
    }

    try {
        const auto separator = target.find("://");
        if (separator == std::string_view::npos) {
            StartIcmp(target, timeout, stop, pending);
        } else if (const auto scheme = target.substr(0, separator);
                   XOS::Common::EqualsIgnoreAsciiCase(scheme, "http") ||
                   XOS::Common::EqualsIgnoreAsciiCase(scheme, "https")) {
            impl_->http_.HeadWithHandler(
                target,
                {.timeout_ = timeout, .stop_token_ = stop},
                [pending](Response response, std::exception_ptr failure) {
                    CompleteHttp(*pending, response.status_, std::move(failure));
                });
        } else {
            pending->Complete(PingStatus::INVALID_TARGET);
        }
    } catch (...) {
        CompleteHttp(*pending, 0, std::current_exception());
    }
}

/**
 * @brief Submit all probes before collecting their results in input order.
 * @param targets Borrowed destinations in the requested result order.
 * @param timeout Deadline for each submitted probe.
 * @return Completed reachability results.
 * @throws std::exception If submission or an asynchronous probe raises an exception.
 */
std::vector<PingResult> PingClient::PingAll(
    std::span<const std::string_view> targets,
    std::chrono::milliseconds         timeout) {
    auto                    pending = PingAllAsync(targets, timeout);
    std::vector<PingResult> results;
    results.reserve(pending.size());
    for (auto& probe : pending) {
        results.push_back(probe.get());
    }
    return results;
}

/**
 * @brief Submit each probe and retain its future in the corresponding input position.
 * @param targets Borrowed destinations in the requested result order.
 * @param timeout Deadline for each submitted probe.
 * @return Independent result futures in input order.
 * @throws std::bad_alloc If result storage cannot be allocated.
 */
std::vector<std::future<PingResult>> PingClient::PingAllAsync(
    std::span<const std::string_view> targets,
    std::chrono::milliseconds         timeout) {
    std::vector<std::future<PingResult>> pending;
    pending.reserve(targets.size());
    for (const auto target : targets) {
        pending.push_back(PingAsync(target, timeout));
    }
    return pending;
}

/**
 * @brief Submit every target with the same handler and its own input index.
 * @param targets Borrowed destinations in the requested result order.
 * @param callback Owned handler called once per completed result.
 * @param timeout Deadline for each submitted probe.
 * @return Callback completion futures in input order.
 * @throws std::invalid_argument If the callback is empty.
 * @throws std::bad_alloc If dispatch state cannot be allocated.
 */
std::vector<std::future<void>> PingClient::PingAllAsync(
    std::span<const std::string_view> targets,
    PingBatchCallback                 callback,
    std::chrono::milliseconds         timeout) {
    if (!callback) {
        throw std::invalid_argument("Ping batch callback must not be empty");
    }

    // Share the same callable across the batch so it can retain one accumulator.
    const auto handler = std::make_shared<PingBatchCallback>(std::move(callback));
    std::vector<std::future<void>> pending;
    pending.reserve(targets.size());
    for (std::size_t index = 0; index < targets.size(); ++index) {
        pending.push_back(PingAsync(
            targets[index],
            [handler, index](PingResult result) { (*handler)(index, result); },
            timeout));
    }
    return pending;
}

/**
 * @brief Borrow an initializer list for callback-based batch submission.
 * @param targets Destinations borrowed during submission.
 * @param callback Owned handler receiving each result and its index.
 * @param timeout Deadline for each submitted probe.
 * @return Callback completion futures in input order.
 * @throws std::invalid_argument If the callback is empty.
 * @throws std::bad_alloc If dispatch state cannot be allocated.
 */
std::vector<std::future<void>> PingClient::PingAllAsync(
    std::initializer_list<std::string_view> targets,
    PingBatchCallback                       callback,
    std::chrono::milliseconds               timeout) {
    return PingAllAsync(std::span(targets.begin(), targets.size()), std::move(callback), timeout);
}

}  // namespace Net
