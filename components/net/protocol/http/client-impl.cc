/**
 * @file client-impl.cc
 * @brief Maintains request order, deadlines and cookies for an independent HTTP client.
 */

#include "client-impl.h"
#include "completion.h"
#include "reactor.h"
#include "request-url.h"
#include "common/files/util.h"

#include <algorithm>

namespace Net {
namespace {

/**
 * @brief Expose a rejected HTTP submission through the regular response future.
 * @param failure Rejection delivered to the caller.
 * @return Future containing the original error.
 */
template <typename T = Response>
std::future<T> RejectedRequest(std::exception_ptr failure) {
    std::promise<T> rejected;
    auto            result = rejected.get_future();
    rejected.set_exception(std::move(failure));
    return result;
}

}  // namespace

/**
 * @brief Initialize cookie state and select a shared HTTP worker.
 * @param options HTTP defaults, connection limits and optional cookie storage.
 * @throws std::invalid_argument If the base URL, timeout or client limits are invalid.
 * @throws Error If libcurl or cookie storage cannot be initialized.
 */
Client::Impl::Impl(ClientOptions options, bool downloadWorker)
    : options_(std::move(options)),
      cookies_(std::move(options_.cookie_file_)),
      reactor_(Detail::HttpReactor::Select(downloadWorker)),
      downloader_(downloadWorker) {
    if (!options_.max_concurrent_requests_ || !options_.max_pending_operations_ ||
        !options_.max_response_header_bytes_) {
        throw std::invalid_argument("HTTP concurrency, queue and header limits must be positive");
    }
    Detail::TimeoutMilliseconds(options_.timeout_);
    Detail::TimeoutMilliseconds(options_.connect_timeout_);
    options_.base_url_ = Detail::NormalizeBaseUrl(options_.base_url_);
    options_.ca_file_ = Detail::ResolveTrustFile(std::move(options_.ca_file_));

    share_.reset(curl_share_init());
    if (!share_) {
        Detail::CheckCurl(CURLE_FAILED_INIT);
    }

    // Each client shares its cookies only between transfers on its assigned worker.
    Detail::CheckShare(curl_share_setopt(share_.get(), CURLSHOPT_SHARE, CURL_LOCK_DATA_COOKIE));
    cookie_handle_ = Detail::CreateEasyHandle();
    Detail::SetOption(cookie_handle_.get(), CURLOPT_SHARE, share_.get());
    Detail::SetOption(cookie_handle_.get(), CURLOPT_COOKIEFILE, "");
    cookies_.Load(cookie_handle_.get());
}

/**
 * @brief Wait for all work accepted by this session.
 */
void Client::Impl::Drain() {
    std::unique_lock lock(mutex_);
    drained_.wait(lock, [this] { return outstanding_ == 0; });
    cookies_.ReleaseWriter();
}

/**
 * @brief Submit a request without waiting for the network.
 * @param method HTTP request method.
 * @param url Absolute URL or request path accepted by this operation.
 * @param body Raw request bytes.
 * @param options Operation or session settings.
 * @return Future containing the response or request failure.
 * @throws std::invalid_argument If the total request timeout is outside the supported range.
 * @throws Error If the request body exceeds the client limit.
 */
std::future<Response> Client::Impl::RequestAsync(
    Method           method,
    std::string_view url,
    std::string_view body,
    RequestOptions   options) {
    if (options.stop_token_.stop_requested()) {
        return RejectedRequest(Detail::HttpCancellation());
    }
    const auto deadline = Detail::Deadline(options.timeout_.value_or(options_.timeout_));
    CheckRequestBodySize(body.size());
    std::unique_ptr<Detail::Transfer> transfer;
    try {
        transfer = std::make_unique<Detail::Transfer>(
            method, url, body, std::move(options), deadline, reactor_);
    } catch (const Error&) {
        return RejectedRequest(std::current_exception());
    }
    auto result = transfer->GetFuture();
    Enqueue(std::move(transfer));
    return result;
}

std::future<void> Client::Impl::DownloadToFileAsync(
    std::string_view url, const std::filesystem::path& destination, RequestOptions options) {
    try {
        return Detail::SubmitFuture<void>([&](auto completion) {
            StartFileDownload(url, destination, std::move(options), std::move(completion));
        });
    } catch (...) {
        return RejectedRequest<void>(std::current_exception());
    }
}

/**
 * @brief Submit an atomic file download with the selected result endpoint.
 * @param url Absolute URL or path relative to the base URL.
 * @param destination File path to resolve before submission.
 * @param options Download limits, timeout and cancellation.
 * @param completion Owned future or callback endpoint.
 */
void Client::Impl::StartFileDownload(
    std::string_view url, const std::filesystem::path& destination,
    RequestOptions options, Detail::Completion<void> completion) {
    if (options.stop_token_.stop_requested()) {
        completion.set_exception(Detail::HttpCancellation());
        return;
    }
    const auto deadline = Detail::Deadline(options.timeout_.value_or(options_.timeout_));
    const auto name = destination.filename();
    if (!XOS::Common::IsValidFilePath(destination) || name.empty() || name == "." || name == "..") {
        throw Error(ErrorKind::INVALID_REQUEST, "Invalid HTTP download destination");
    }
    std::error_code error;
    auto absolute = std::filesystem::absolute(destination, error);
    if (error) {
        throw Error(ErrorKind::FILE_STORAGE, "Resolve HTTP download destination: " + error.message(), error);
    }
    auto file = std::make_unique<Detail::Transfer::FileDownload>(
        Detail::Transfer::FileDownload{std::move(absolute), std::move(completion), {}, 0});
    Enqueue(std::make_unique<Detail::Transfer>(
        Method::GET, url, std::string_view{}, std::move(options), deadline, reactor_, std::move(file)));
}

/**
 * @brief Queue a cookie clear between earlier and later requests.
 * @return Future resolved after the cookie clear succeeds or fails.
 */
std::future<void> Client::Impl::ClearCookiesAsync(
    std::optional<std::chrono::milliseconds> timeout) {
    return Detail::SubmitFuture<void>([&](auto completion) {
        StartCookieClear(timeout, std::move(completion));
    });
}

/**
 * @brief Insert a cookie-clear barrier with the supplied completion.
 * @param timeout Optional deadline to begin clearing.
 * @param completion Owned future or callback endpoint.
 */
void Client::Impl::StartCookieClear(
    std::optional<std::chrono::milliseconds> timeout, Detail::Completion<void> completion) {
    Enqueue(CookieClear{Detail::Deadline(timeout.value_or(options_.timeout_)), std::move(completion)});
}

/**
 * @brief Deliver a protocol result directly at HTTP completion without waiting on a future.
 */
void Client::Impl::RequestWithHandler(
    Method method, std::string_view url, std::string_view body,
    RequestOptions options, Detail::Transfer::ResultHandler handler) {
    if (options.stop_token_.stop_requested()) {
        handler({}, Detail::HttpCancellation());
        return;
    }
    const auto deadline = Detail::Deadline(options.timeout_.value_or(options_.timeout_));
    CheckRequestBodySize(body.size());
    std::unique_ptr<Detail::Transfer> transfer;
    try {
        transfer = std::make_unique<Detail::Transfer>(
            method, url, body, std::move(options), deadline, reactor_, handler);
    } catch (const Error&) {
        handler({}, std::current_exception());
        return;
    }
    Enqueue(std::move(transfer));
}

/**
 * @brief Submit a request and deliver its result on the callback pool.
 * @param method HTTP request method.
 * @param url Absolute URL or request path accepted by this operation.
 * @param body Raw request bytes.
 * @param options Operation or session settings.
 * @param callbacks Handlers owned by the asynchronous operation.
 * @return Future settled after callback dispatch.
 * @throws Error If the shared HTTP callback budget is full.
 */
std::future<void> Client::Impl::RequestWithCallbacks(
    Method           method,
    std::string_view url,
    std::string_view body,
    RequestOptions   options,
    RequestCallbacks callbacks) {
    auto completion = std::make_shared<Detail::HttpCompletion>(std::move(callbacks));
    auto result     = completion->GetFuture();
    try {
        if (options.stop_token_.stop_requested()) {
            completion->Fail(Detail::HttpCancellation());
            return result;
        }
        const auto deadline = Detail::Deadline(options.timeout_.value_or(options_.timeout_));
        CheckRequestBodySize(body.size());
        Enqueue(
            std::make_unique<Detail::Transfer>(
                method, url, body, std::move(options), deadline, reactor_, completion));
    } catch (...) {
        completion->Fail(std::current_exception());
    }
    return result;
}

/**
 * @brief Reject an oversized request body before copying it for the I/O worker.
 * @param bytes Request body size in bytes.
 * @throws Error If the request body exceeds the client limit.
 */
void Client::Impl::CheckRequestBodySize(std::size_t bytes) const {
    if (bytes > options_.max_request_body_bytes_) {
        throw Error(ErrorKind::INVALID_REQUEST, "HTTP request exceeded its body byte limit");
    }
}

/**
 * @brief Add request or cookie work and wake the assigned HTTP reactor.
 * @param work Owned request or cookie command, settled with backpressure when full.
 */
void Client::Impl::Enqueue(Work work) {
    const auto* transfer = std::get_if<std::unique_ptr<Detail::Transfer>>(&work);
    const auto  bytes    = RequestBodySize(work);
    const auto  deadline = WorkDeadline(work);
    const auto  stop     = transfer ? (*transfer)->StopToken() : Net::StopToken{};
    {
        std::unique_lock lock(mutex_);
        if (stop.stop_requested()) {
            lock.unlock();
            (*transfer)->Fail(Detail::HttpCancellation());
            return;
        }
        if (pending_.size() >= options_.max_pending_operations_ ||
            bytes > options_.max_pending_request_body_bytes_ - pending_body_bytes_) {
            lock.unlock();
            const auto failure = std::make_exception_ptr(
                Error(ErrorKind::BACKPRESSURE, "HTTP client queue reached its configured limit"));
            FailWork(work, failure);
            return;
        }
        pending_.push_back(std::move(work));
        pending_deadline_ = std::min(pending_deadline_, deadline);
        pending_body_bytes_ += bytes;
        ++outstanding_;
    }
    try {
        reactor_.Notify(shared_from_this());
        // A stop notification can reach the reactor before this client is published.
        if (stop.stop_requested()) {
            reactor_.NotifyCancellation();
        }
    } catch (...) {
        FailPending(std::current_exception());
    }
}

/**
 * @brief Complete a request or cookie command with an error.
 * @param work Submitted request or cookie command to settle.
 * @param error Exception delivered through its completion channel.
 */
void Client::Impl::FailWork(Work& work, const std::exception_ptr& error) {
    if (auto* clear = std::get_if<CookieClear>(&work)) {
        clear->completion.set_exception(error);
    } else {
        std::get<std::unique_ptr<Detail::Transfer>>(work)->Fail(error);
    }
}

std::chrono::steady_clock::time_point Client::Impl::WorkDeadline(const Work& work) noexcept {
    const auto* clear = std::get_if<CookieClear>(&work);
    return clear ? clear->deadline : std::get<std::unique_ptr<Detail::Transfer>>(work)->GetDeadline();
}

/**
 * @brief Measure the upload retained by one queued operation.
 * @param work Request or cookie command.
 * @return Request body size in bytes, or zero for a cookie command.
 */
std::size_t Client::Impl::RequestBodySize(const Work& work) noexcept {
    const auto* transfer = std::get_if<std::unique_ptr<Detail::Transfer>>(&work);
    return transfer ? (*transfer)->RequestBodySize() : 0;
}

/**
 * @brief Admit a bounded batch while honoring the per-client cookie barrier.
 * @param reactor The assigned HTTP worker that starts the admitted transfers.
 */
void Client::Impl::StartReadyWork(Detail::HttpReactor& reactor) {
    for (int batch = 0; batch < 32 && active_ < options_.max_concurrent_requests_; ++batch) {
        Work work;
        {
            std::lock_guard lock(mutex_);
            if (pending_.empty() ||
                (active_ && std::holds_alternative<CookieClear>(pending_.front()))) {
                return;
            }
            work = std::move(pending_.front());
            pending_.pop_front();
            pending_body_bytes_ -= RequestBodySize(work);
        }
        if (auto* clear = std::get_if<CookieClear>(&work)) {
            try {
                if (std::chrono::steady_clock::now() >= clear->deadline) {
                    Detail::CheckCurl(CURLE_OPERATION_TIMEDOUT, "HTTP cookie clear expired in the queue");
                }
                cookies_.Clear(cookie_handle_.get());
                clear->completion.set_value();
            } catch (...) {
                clear->completion.set_exception(std::current_exception());
            }
        } else {
            auto& transfer = std::get<std::unique_ptr<Detail::Transfer>>(work);
            try {
                transfer->Configure(options_, share_.get(), downloader_);
                reactor.Start(shared_from_this(), transfer);
                ++active_;
                continue;
            } catch (...) {
                transfer->Fail(std::current_exception());
            }
        }
        CompleteWork();
    }
}

/**
 * @brief Persist cookie changes and settle a finished transfer.
 * @param transfer Transfer state being attached or finalized.
 * @param result Final libcurl result code.
 * @param failure Earlier transfer failure, if the reactor could not finish the exchange.
 */
void Client::Impl::CompleteTransfer(
    Detail::Transfer& transfer, CURLcode result, std::exception_ptr failure) {
    const bool cancelled = transfer.StopRequested();
    std::exception_ptr cookieFailure;
    try {
        // Received headers can update session cookies before a transfer fails or is stopped.
        cookies_.Save(cookie_handle_.get(), transfer.ReceivedCookie());
    } catch (...) {
        cookieFailure = std::current_exception();
    }
    if (cancelled) {
        failure = Detail::HttpCancellation();
    } else if (!failure) {
        try {
            transfer.Complete(result, cookieFailure);
        } catch (...) {
            failure = std::current_exception();
        }
    }
    if (failure) {
        transfer.Fail(std::move(failure));
    }
    --active_;
    CompleteWork();
}

/**
 * @brief Settle cancelled and expired requests and update the next reactor deadline.
 * @param wakeAt Earliest time the reactor should wake, reduced as needed.
 * @param checkCancellation Whether cancellation notifications are ready to process.
 * @return True while the client still has queued work.
 */
bool Client::Impl::Pending(
    std::chrono::steady_clock::time_point& wakeAt, bool checkCancellation) {
    using Clock = std::chrono::steady_clock;
    const auto now = Clock::now();
    std::lock_guard lock(mutex_);
    if (!pending_.empty() && (checkCancellation || now >= pending_deadline_)) {
        pending_deadline_ = Clock::time_point::max();
        const auto expired = std::erase_if(pending_, [&](Work& work) {
            const auto* transfer = std::get_if<std::unique_ptr<Detail::Transfer>>(&work);
            const auto  deadline = WorkDeadline(work);
            const bool cancelled = transfer && (*transfer)->StopRequested();
            if (cancelled || deadline <= now) {
                const auto bytes   = RequestBodySize(work);
                auto       failure = cancelled ? Detail::HttpCancellation()
                                               : std::make_exception_ptr(Error(
                                                     ErrorKind::TIMEOUT,
                                                     "HTTP operation timed out in the queue",
                                                     CURLE_OPERATION_TIMEDOUT));
                FailWork(work, failure);
                pending_body_bytes_ -= bytes;
                return true;
            }
            pending_deadline_ = std::min(pending_deadline_, deadline);
            return false;
        });
        outstanding_ -= expired;
        if (outstanding_ == 0) {
            drained_.notify_all();
        }
    }
    if (pending_.empty()) {
        pending_deadline_ = Clock::time_point::max();
        return false;
    }
    wakeAt = std::min(wakeAt, pending_deadline_);
    if (active_ < options_.max_concurrent_requests_ &&
        (active_ == 0 ||
         std::holds_alternative<std::unique_ptr<Detail::Transfer>>(pending_.front()))) {
        wakeAt = now;
    }
    return true;
}

/**
 * @brief Release one outstanding work item and notify waiting destructors.
 */
void Client::Impl::CompleteWork() {
    std::lock_guard lock(mutex_);
    if (--outstanding_ == 0) {
        drained_.notify_all();
    }
}

/**
 * @brief Settle the work still queued for this client after a reactor failure.
 * @param error Original exception to deliver to the caller.
 */
void Client::Impl::FailPending(std::exception_ptr error) {
    std::deque<Work> pending;
    {
        std::lock_guard lock(mutex_);
        pending.swap(pending_);
        pending_body_bytes_ = 0;
        pending_deadline_   = std::chrono::steady_clock::time_point::max();
    }
    for (auto& work : pending) {
        FailWork(work, error);
    }
    std::lock_guard lock(mutex_);
    outstanding_ -= pending.size();
    if (outstanding_ == 0) {
        drained_.notify_all();
    }
}

}  // namespace Net
