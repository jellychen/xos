/**
 * @file client.cc
 * @brief Routes reachability probes through the existing HTTP and ICMP schedulers.
 */

#include "client.h"
#include "pending-ping.h"
#include "core/error.h"

#if NXR_NET_HAS_HTTP
#include "protocol/http/client.h"
#endif

#include "common/strings/ascii.h"
#if !defined(NXR_NET_NO_IP_PING)
#include <link-probe/async-worker.h>
#endif

#include <exception>
#include <mutex>
#include <optional>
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

#if !defined(NXR_NET_NO_IP_PING)
/**
 * @brief Map diagnostic outcomes into the public reachability states.
 * @param status Outcome from the ICMP backend or its scheduler.
 * @return Corresponding ping outcome.
 */
[[maybe_unused]] PingStatus Classify(XOS::LinkProbe::Status status) noexcept {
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
#endif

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
 * @brief Submit a numeric ICMP Echo request to Link Probe's readiness loop.
 * @param target Borrowed numeric address, validated before scheduling.
 * @param deadline Absolute end of the caller's probe budget.
 * @param stop Token that cancels native I/O and pending admission.
 * @param pending Shared completion retained until Link Probe reports the outcome.
 */
void StartIcmp(
    std::string_view                            target,
    Clock::time_point                           deadline,
    const StopToken&                            stop,
    const std::shared_ptr<Detail::PendingPing>& pending) {
#if defined(NXR_NET_NO_IP_PING) || (defined(__APPLE__) && TARGET_OS_WATCH)
    static_cast<void>(target);
    static_cast<void>(deadline);
    static_cast<void>(stop);
    pending->Complete(PingStatus::UNAVAILABLE);
#else
    const auto limit = std::chrono::ceil<std::chrono::milliseconds>(deadline - Clock::now());
    if (limit <= 0ms) {
        pending->Complete(PingStatus::TIMEOUT);
        return;
    }
    Detail::CallbackPool::Operations();
    const auto rejection = XOS::LinkProbe::Detail::TrySubmitProbe(
        target,
        {.count_ = 1, .timeout_ = limit, .numeric_only_ = true},
        stop,
        [pending](XOS::LinkProbe::Result&& result, std::exception_ptr failure) noexcept {
            try {
                if (failure) {
                    pending->Fail(std::move(failure));
                } else {
                    pending->Complete(Classify(result.status_));
                }
            } catch (...) {
                // Nothing can escape the native readiness callback.
            }
        },
        false,
        deadline);
    if (rejection) {
        pending->Complete(Classify(*rejection));
    }
#endif
}

}  // namespace

/**
 * @brief Owns probe cancellation and initializes the HTTPS-capable session on demand.
 */
class PingClient::Impl {
public:

    /**
     * @brief Resolve the trust path against the working directory at construction.
     * @param caFile PEM trust bundle, or empty for system trust.
     * @throws std::filesystem::filesystem_error If a relative path cannot be resolved.
     * @throws std::bad_alloc If configuration or cancellation state cannot be allocated.
     */
    explicit Impl([[maybe_unused]] const std::filesystem::path& caFile)
#if NXR_NET_HAS_HTTP
        : ca_file_(caFile.empty() ? caFile : std::filesystem::absolute(caFile))
#endif
    {
    }

#if NXR_NET_HAS_HTTP
    /**
     * @brief Initialize the HTTP backend only when an HTTP(S) probe needs it.
     * @return Session shared by URL probes for this client.
     * @throws Error If the HTTP session cannot be initialized.
     */
    Client& GetHttp() {
        std::call_once(http_once_, [this] {
            http_.emplace(ClientOptions{
                .follow_redirects_        = false,
                .throw_on_http_error_     = false,
                .ca_file_                 = ca_file_,
                .max_response_body_bytes_ = 0});
        });
        return *http_;
    }
#endif

    /**
     * @brief Source observed by every outstanding probe.
     */
    StopSource stop_;

#if NXR_NET_HAS_HTTP
private:

    /**
     * @brief Resolved trust path and one lazily initialized header-only HTTP session.
     */
    const std::filesystem::path ca_file_;
    std::once_flag              http_once_;
    std::optional<Client>       http_;
#endif
};

/**
 * @brief Create the cancellation owner and store HTTPS settings for later use.
 * @param caFile Optional PEM trust bundle. An empty path uses system trust.
 * @throws std::filesystem::filesystem_error If a relative CA path cannot be resolved.
 * @throws std::bad_alloc If client or cancellation state cannot be allocated.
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
 * @throws Error If the Ping callback admission limit is reached.
 */
std::future<void> PingClient::PingAsync(
    std::string_view          target,
    PingCallback              callback,
    std::chrono::milliseconds timeout) {
    if (!callback) {
        throw std::invalid_argument("Ping callback must not be empty");
    }
    using Delivery      = Detail::PendingPing::Delivery;
    const auto delivery = std::make_shared<Delivery>(std::move(callback), Delivery::Reserve(1));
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
            if (target.size() > 255) {
                pending->Complete(PingStatus::INVALID_TARGET);
                return;
            }
            StartIcmp(target, pending->GetStartTime() + timeout, stop, pending);
        } else if (const auto scheme = target.substr(0, separator);
                   XOS::Common::EqualsIgnoreAsciiCase(scheme, "http") ||
                   XOS::Common::EqualsIgnoreAsciiCase(scheme, "https")) {
#if NXR_NET_HAS_HTTP
            auto&      http      = impl_->GetHttp();
            const auto remaining = std::chrono::ceil<std::chrono::milliseconds>(
                pending->GetStartTime() + timeout - Clock::now());
            if (remaining <= 0ms) {
                pending->Complete(PingStatus::TIMEOUT);
                return;
            }
            http.HeadWithHandler(
                target,
                {.timeout_ = remaining, .stop_token_ = stop},
                [pending](Response response, std::exception_ptr failure) {
                    CompleteHttp(*pending, response.status_, std::move(failure));
                });
#else
            pending->Complete(PingStatus::UNAVAILABLE);
#endif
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
 * @throws Error If the full batch cannot be admitted.
 */
std::vector<std::future<void>> PingClient::PingAllAsync(
    std::span<const std::string_view> targets,
    PingBatchCallback                 callback,
    std::chrono::milliseconds         timeout) {
    if (!callback) {
        throw std::invalid_argument("Ping batch callback must not be empty");
    }

    // Admit the whole batch first so a capacity failure never leaves partial submissions.
    using Delivery     = Detail::PendingPing::Delivery;
    auto       slots   = Delivery::Reserve(targets.size());
    const auto handler = std::make_shared<PingBatchCallback>(std::move(callback));
    const auto stop    = impl_->stop_.get_token();
    std::vector<std::future<void>> pending;
    pending.reserve(targets.size());
    for (std::size_t index = 0; index < targets.size(); ++index) {
        const auto delivery = std::make_shared<Delivery>(
            [handler, index](PingResult result) { (*handler)(index, result); }, slots.Split(1));
        pending.push_back(delivery->promise_.get_future());
        const auto probe = std::make_shared<Detail::PendingPing>(stop, delivery);
        Submit(targets[index], timeout, probe);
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
 * @throws Error If the full batch cannot be admitted.
 */
std::vector<std::future<void>> PingClient::PingAllAsync(
    std::initializer_list<std::string_view> targets,
    PingBatchCallback                       callback,
    std::chrono::milliseconds               timeout) {
    return PingAllAsync(std::span(targets.begin(), targets.size()), std::move(callback), timeout);
}

/**
 * @brief Dispatch the probe status or an infrastructure exception.
 * @param target Borrowed numeric IP address or HTTP(S) URL.
 * @param callback Owned result handler.
 * @param timeout Per-probe deadline.
 * @return Future for callback dispatch.
 */
std::future<void> PingClient::PingWithCallback(
    std::string_view target, AsyncCallback<PingResult> callback, std::chrono::milliseconds timeout) {
    return Detail::SubmitCallback<PingResult>(std::move(callback), [&](auto completion) {
        auto pending = std::make_shared<Detail::PendingPing>(
            impl_->stop_.get_token(), std::move(completion));
        Submit(target, timeout, pending);
    });
}

}  // namespace Net
