/**
 * @file client-impl.h
 * @brief Per-client request queue and cookie state.
 */

#ifndef NXR_NET_PROTOCOL_HTTP_CLIENT_IMPL_H
#define NXR_NET_PROTOCOL_HTTP_CLIENT_IMPL_H

#include "client.h"
#include "cookie-store.h"
#include "core/curl-support.h"
#include "transfer.h"

#include <condition_variable>
#include <deque>
#include <mutex>
#include <variant>

namespace Net {

/**
 * @brief Maintains one asynchronous HTTP session and its isolated cookies.
 */
class Client::Impl final : public std::enable_shared_from_this<Client::Impl> {
public:

    /**
     * @brief Initialize cookie state and select a shared HTTP worker.
     * @param options Operation or session settings.
     */
    explicit Impl(ClientOptions options, bool downloadWorker = false);

    /**
     * @brief Wait for all work accepted by this session.
     */
    void Drain();

    /**
     * @brief Submit a request without waiting for the network.
     * @param method HTTP request method.
     * @param url Absolute URL or request path accepted by this operation.
     * @param body Raw request bytes.
     * @param options Operation or session settings.
     * @return Future containing the response or request failure.
     */
    std::future<Response> RequestAsync(
        Method           method,
        std::string_view url,
        std::string_view body,
        RequestOptions   options);

    std::future<void> DownloadToFileAsync(
        std::string_view url, const std::filesystem::path& destination, RequestOptions options);

    void StartFileDownload(
        std::string_view url, const std::filesystem::path& destination,
        RequestOptions options, Detail::Completion<void> completion);

    /**
     * @brief Submit a request with an internal result handler that runs on the I/O worker.
     * @param method HTTP request method.
     * @param url Absolute URL or request path.
     * @param body Request bytes copied before returning.
     * @param options Per-request overrides.
     * @param handler Bounded internal callback that does not throw or block.
     */
    void RequestWithHandler(
        Method method, std::string_view url, std::string_view body,
        RequestOptions options, Detail::Transfer::ResultHandler handler);

    /**
     * @brief Queue a cookie clear between earlier and later requests.
     * @return Future resolved after the cookie clear succeeds or fails.
     */
    std::future<void> ClearCookiesAsync(std::optional<std::chrono::milliseconds> timeout = {});

    void StartCookieClear(
        std::optional<std::chrono::milliseconds> timeout, Detail::Completion<void> completion);

    /**
     * @brief Submit a request and deliver its result on the callback pool.
     * @param method HTTP request method.
     * @param url Absolute URL or request path accepted by this operation.
     * @param body Raw request bytes.
     * @param options Operation or session settings.
     * @param callbacks Handlers owned by the asynchronous operation.
     * @return Future settled after callback dispatch.
     */
    std::future<void> RequestWithCallbacks(
        Method           method,
        std::string_view url,
        std::string_view body,
        RequestOptions   options,
        RequestCallbacks callbacks);

private:

    friend class Detail::HttpReactor;

    struct CookieClear {
        std::chrono::steady_clock::time_point deadline;
        Detail::Completion<void> completion;
    };

    using Work = std::variant<std::unique_ptr<Detail::Transfer>, CookieClear>;

    [[nodiscard]] static std::chrono::steady_clock::time_point WorkDeadline(const Work& work) noexcept;

    /**
     * @brief Reject an oversized request body before copying it for the I/O worker.
     * @param bytes Request body size in bytes.
     * @throws Error If the request body exceeds the client limit.
     */
    void CheckRequestBodySize(std::size_t bytes) const;

    /**
     * @brief Add request or cookie work and wake the assigned HTTP reactor.
     * @param work Owned request or cookie command, settled with backpressure when full.
     */
    void Enqueue(Work work);

    /**
     * @brief Complete a request or cookie command with an error.
     * @param work Submitted request or cookie command to settle.
     * @param error Exception delivered through its completion channel.
     */
    static void FailWork(Work& work, const std::exception_ptr& error);

    /**
     * @brief Measure the upload retained by one queued operation.
     * @param work Request or cookie command.
     * @return Request body size in bytes, or zero for a cookie command.
     */
    [[nodiscard]] static std::size_t RequestBodySize(const Work& work) noexcept;

    /**
     * @brief Admit a bounded batch while honoring the per-client cookie barrier.
     * @param reactor The assigned libcurl I/O worker or its Multi handle.
     */
    void StartReadyWork(Detail::HttpReactor& reactor);

    /**
     * @brief Persist cookie changes and settle a finished transfer.
     * @param transfer Transfer state being attached or finalized.
     * @param result Final libcurl result code.
     */
    void CompleteTransfer(
        Detail::Transfer& transfer, CURLcode result, std::exception_ptr failure);

    /**
     * @brief Settle cancelled and expired requests and update the next reactor deadline.
     * @param wakeAt Earliest time the reactor should wake, reduced as needed.
     * @param checkCancellation Whether cancellation notifications are ready to process.
     * @return True while the client still has queued work.
     */
    bool Pending(std::chrono::steady_clock::time_point& wakeAt, bool checkCancellation);

    /**
     * @brief Release one outstanding work item and notify waiting destructors.
     */
    void CompleteWork();

    /**
     * @brief Settle the work still queued for this client after a reactor failure.
     * @param error Original exception to deliver to the caller.
     */
    void FailPending(std::exception_ptr error);

    /**
     * @brief Owned configuration for the session, connection or request.
     */
    ClientOptions options_;

    /**
     * @brief Cookie jar associated with this HTTP client.
     */
    Detail::CookieStore cookies_;

    /**
     * @brief libcurl share handle storing this client's isolated cookie engine.
     */
    Detail::ShareHandle share_{nullptr, curl_share_cleanup};

    /**
     * @brief Easy handle used to load, sample and clear shared cookies.
     */
    Detail::EasyHandle cookie_handle_{nullptr, curl_easy_cleanup};

    /**
     * @brief Worker assigned to this session for its I/O lifetime.
     */
    Detail::HttpReactor& reactor_;

    const bool downloader_;

    /**
     * @brief Number of transfers active on this client's worker.
     */
    std::size_t active_ = 0;

    /**
     * @brief Protects the request queue and outstanding-work count.
     */
    std::mutex mutex_;

    /**
     * @brief Signals when the HTTP client has no outstanding work.
     */
    std::condition_variable drained_;

    /**
     * @brief Operations waiting for admission or completion.
     */
    std::deque<Work> pending_;

    /**
     * @brief Earliest queued request deadline, guarded by mutex_.
     */
    std::chrono::steady_clock::time_point pending_deadline_ =
        std::chrono::steady_clock::time_point::max();

    /**
     * @brief Sum of upload body bytes in pending_, guarded by mutex_.
     */
    std::size_t pending_body_bytes_ = 0;

    /**
     * @brief Count of accepted HTTP work that has not settled.
     */
    std::size_t outstanding_ = 0;
};

}  // namespace Net

#endif  // NXR_NET_PROTOCOL_HTTP_CLIENT_IMPL_H
