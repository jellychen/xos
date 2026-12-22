/**
 * @file transfer.h
 * @brief Per-request state owned by the libcurl worker.
 */

#ifndef NXR_NET_PROTOCOL_HTTP_TRANSFER_H
#define NXR_NET_PROTOCOL_HTTP_TRANSFER_H

#include "core/stop-token.h"
#include "client-options.h"
#include "core/curl-support.h"
#include "core/completion.h"
#include "method.h"
#include "core/payload-reservation.h"
#include "request-options.h"
#include "request-url.h"
#include "response.h"
#include "common/files/atomic-file-writer.h"

#include <array>
#include <exception>
#include <functional>
#include <future>
#include <optional>
#include <variant>

namespace Net::Detail {

class HttpCompletion;
class HttpReactor;

/** @brief Current aggregate payload charged to live HTTP responses. */
[[nodiscard]] std::size_t BufferedHttpResponseBytes() noexcept;

/**
 * @brief Create the failure returned when a caller stops an HTTP request.
 * @return Exception pointer carrying ErrorKind::CANCELLED.
 */
[[nodiscard]] std::exception_ptr HttpCancellation();

/**
 * @brief Owns libcurl state, buffers and completion for one HTTP request.
 */
class Transfer final {
public:

    struct FileDownload {
        std::filesystem::path destination;
        Detail::Completion<void> promise;
        std::optional<XOS::Common::AtomicFileWriter> writer;
        std::size_t bytes = 0;
    };

    using ResultHandler = std::function<void(Response, std::exception_ptr)>;
    using Completion = std::variant<
        std::promise<Response>, std::shared_ptr<HttpCompletion>, ResultHandler,
        std::unique_ptr<FileDownload>>;

    /**
     * @brief Own the request inputs needed after submission.
     * @param method HTTP request method.
     * @param url Absolute URL or request path accepted by this operation.
     * @param body Raw request bytes.
     * @param options Operation or session settings.
     * @param deadline Absolute time on the steady clock.
     * @param reactor I/O worker to wake when the caller requests cancellation.
     * @param completion Response promise, application callbacks or internal result handler.
     * @throws Error If the shared HTTP request budget is full.
     */
    Transfer(
        Method                                method,
        std::string_view                      url,
        std::string_view                      body,
        RequestOptions                        options,
        std::chrono::steady_clock::time_point deadline,
        HttpReactor&                          reactor,
        Completion                           completion = {});

    /**
     * @brief Obtain the single future associated with the promised operation.
     * @return Future carrying the operation's eventual result.
     */
    [[nodiscard]] std::future<Response> GetFuture();

    /**
     * @brief Borrow the configured easy handle.
     * @return Easy handle, or null before configuration.
     */
    [[nodiscard]] CURL* Handle() const noexcept;

    /**
     * @brief Read the absolute request deadline.
     * @return Absolute steady-clock deadline.
     */
    [[nodiscard]] std::chrono::steady_clock::time_point GetDeadline() const noexcept;

    /**
     * @brief Measure the upload retained while this operation is queued.
     * @return Request body size in bytes.
     */
    [[nodiscard]] std::size_t RequestBodySize() const noexcept;

    /**
     * @brief Check whether the caller has requested cancellation.
     * @return True when the operation's stop token has been triggered.
     */
    [[nodiscard]] bool StopRequested() const noexcept;

    /**
     * @brief Copy the cancellation token so submission can check it after publishing work.
     * @return Token shared with the queued transfer.
     */
    [[nodiscard]] Net::StopToken StopToken() const noexcept {
        return options_.stop_token_;
    }

    /**
     * @brief Report whether any response header could have updated the session cookies.
     */
    [[nodiscard]] bool ReceivedCookie() const noexcept {
        return received_cookie_;
    }

    /**
     * @brief Build the easy transfer using client defaults and request overrides.
     * @param defaults Client settings to merge with the individual request.
     * @param cookies Borrowed libcurl share handle containing this client's cookies.
     * @param downloader Whether to apply the download redirect policy to every hop.
     */
    void Configure(const ClientOptions& defaults, CURLSH* cookies, bool downloader);

    /**
     * @brief Prepare the detached easy handle for an allowed same-origin redirect.
     * @param result Result of the previous hop.
     * @return True if the reactor should attach the easy handle again.
     */
    [[nodiscard]] bool FollowRedirect(CURLcode result);

    /**
     * @brief Publish the response or report a rejected HTTP status.
     * @param result Final libcurl result code.
     * @param cookieFailure Persistence failure to report if the transfer otherwise succeeds.
     */
    void Complete(CURLcode result, const std::exception_ptr& cookieFailure);

    /**
     * @brief Complete the operation through its error path.
     * @param error Original exception to deliver to the caller.
     */
    void Fail(std::exception_ptr error);

private:

    /**
     * @brief Reserve capacity for request data retained through the transfer.
     * @param url Borrowed request URL supplied by the caller.
     * @param body Borrowed body bytes supplied by the caller.
     * @throws Error If the shared HTTP request budget is full.
     */
    void ReserveRequestPayload(std::string_view url, std::string_view body);

    /**
     * @brief Set libcurl's timeout from the original absolute request deadline.
     */
    void ConfigureRemainingTimeout();

    /**
     * @brief Resolve a redirect at the end of its response header block.
     * @return True if the caller should stop reading an intermediate response body.
     */
    [[nodiscard]] bool PrepareRedirect();

    /**
     * @brief Release the detached easy handle and its request data before settling the result.
     */
    void ReleaseRequest() noexcept;

    /**
     * @brief Charge incoming response data before copying it.
     * @param bytes Additional response payload in bytes.
     * @throws Error If concurrent HTTP transfers have used the shared response budget.
     */
    void ReserveResponsePayload(std::size_t bytes);

    /**
     * @brief Drop buffered response data and return its budget.
     */
    void DiscardResponse() noexcept;

    /** @brief Borrow the file destination if this transfer streams to disk. */
    [[nodiscard]] FileDownload* Download() noexcept;

    /** @brief Open the private staging file on demand. */
    static XOS::Common::AtomicFileWriter& DownloadWriter(FileDownload& download);

    /** @brief Honor the stop token and deadline before disk I/O or publication. */
    void CheckDownloadDeadline() const;

    /**
     * @brief Append a libcurl response body chunk.
     * @param data Input bytes borrowed for the duration of the call.
     * @param size Size of one libcurl callback element in bytes.
     * @param count Number of elements supplied by libcurl.
     * @param context Pointer to the transfer owning the callback buffers.
     * @return Accepted byte count or CURL_WRITEFUNC_ERROR to abort the transfer.
     */
    static std::size_t
    WriteBody(char* data, std::size_t size, std::size_t count, void* context) noexcept;

    /**
     * @brief Collect header fields and reset response data at a new status line.
     * @param data Input bytes borrowed for the duration of the call.
     * @param size Size of one libcurl callback element in bytes.
     * @param count Number of elements supplied by libcurl.
     * @param context Pointer to the transfer owning the callback buffers.
     * @return Accepted byte count or CURL_WRITEFUNC_ERROR to abort the transfer.
     */
    static std::size_t
    WriteHeader(char* data, std::size_t size, std::size_t count, void* context) noexcept;

    /**
     * @brief HTTP method for this transfer.
     */
    Method method_;

    /**
     * @brief Charged storage for queued and active request data.
     */
    PayloadReservation request_reservation_;

    /**
     * @brief Admission slot covering both queued and attached HTTP requests.
     */
    PayloadReservation request_slot_;

    /**
     * @brief Owned URL text.
     */
    std::string url_;

    /**
     * @brief Owned request bytes borrowed by libcurl during the transfer.
     */
    std::string body_;

    /**
     * @brief Owned configuration for the session, connection or request.
     */
    RequestOptions options_;

    /**
     * @brief Absolute operation deadline on the monotonic clock.
     */
    std::chrono::steady_clock::time_point deadline_;

    /**
     * @brief Either the request's response promise or its callback completion.
     */
    Completion completion_;

    /**
     * @brief Shared receive capacity reserved while this transfer owns its response.
     */
    PayloadReservation response_reservation_;

    /**
     * @brief Response retained for the active request or HTTP status error.
     */
    Response response_;

    /**
     * @brief Exception captured by a libcurl callback before it returns to C.
     */
    std::exception_ptr callback_error_;

    /**
     * @brief Maximum decoded body bytes accepted for this transfer.
     */
    std::size_t response_body_limit_ = 0;

    /**
     * @brief Remaining header bytes across all response blocks for this transfer.
     */
    std::size_t response_header_budget_ = 0;

    /**
     * @brief libcurl diagnostic buffer kept alive with the transfer.
     */
    std::array<char, CURL_ERROR_SIZE> error_buffer_{};

    /**
     * @brief libcurl header list retained until the transfer completes.
     */
    std::unique_ptr<curl_slist, decltype(&curl_slist_free_all)> headers_{
        nullptr,
        curl_slist_free_all};

    /**
     * @brief Easy handle owned for the lifetime of the transfer or active socket.
     */
    EasyHandle handle_{nullptr, curl_easy_cleanup};

    /**
     * @brief Whether a final non-2xx status is an error.
     */
    bool throw_on_http_error_ = true;
    bool received_cookie_ = false;

    /**
     * @brief Remaining redirects that require an origin check by this transfer.
     */
    std::optional<unsigned int> redirects_left_;

    /**
     * @brief Validated next hop and whether libcurl was asked to stop at the headers.
     */
    std::optional<HttpRedirect> redirect_target_;
    bool allow_cross_origin_download_ = false;
    bool redirect_body_skipped_ = false;

    /**
     * @brief Registration retained while the operation can wake its I/O worker.
     */
    std::optional<Net::StopCallback<std::function<void()>>> cancellation_;
};

}  // namespace Net::Detail

#endif  // NXR_NET_PROTOCOL_HTTP_TRANSFER_H
