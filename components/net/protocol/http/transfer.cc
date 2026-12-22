/**
 * @file transfer.cc
 * @brief Configures one HTTP request and collects its response.
 */

#include "transfer.h"
#include "core/error.h"
#include "curl-headers.h"
#include "completion.h"
#include "fields.h"
#include "reactor.h"

#include <algorithm>
#include <cstdint>
#include <limits>
#include <utility>

namespace Net::Detail {
namespace {

/**
 * @brief Combined storage limit for inputs owned by queued and active HTTP requests.
 */
constinit PayloadBudget httpRequestBudget{128 * 1024 * 1024};

/**
 * @brief Process-wide bound on queued and attached HTTP requests.
 */
constinit PayloadBudget httpRequestSlots{8192};

/**
 * @brief Combined storage limit for response data buffered by live HTTP transfers.
 */
constinit PayloadBudget httpResponseBudget{128 * 1024 * 1024};

/**
 * @brief Apply the method and borrow the request body for the transfer.
 * @param handle Easy handle being configured.
 * @param method HTTP method.
 * @param body Body kept alive by the transfer until completion.
 * @throws std::invalid_argument If the method is unknown or disallows the provided body.
 * @throws std::length_error If the body is larger than libcurl can represent.
 * @throws Error If libcurl rejects a request option.
 */
void ConfigureMethod(CURL* handle, Method method, const std::string& body) {
    if ((method == Method::GET || method == Method::HEAD) && !body.empty()) {
        throw std::invalid_argument("GET and HEAD require an empty request body");
    }
    if (method == Method::POST || !body.empty()) {
        if (body.size() > static_cast<std::uintmax_t>(std::numeric_limits<curl_off_t>::max())) {
            throw std::length_error("HTTP request body exceeds the libcurl size limit");
        }
        SetOption(handle, CURLOPT_POSTFIELDSIZE_LARGE, static_cast<curl_off_t>(body.size()));
        SetOption(handle, CURLOPT_POSTFIELDS, body.c_str());
        if (method != Method::POST) {
            // libcurl uses its POST body reader for custom verbs as well.
            SetOption(handle, CURLOPT_POSTREDIR, CURL_REDIR_POST_301 | CURL_REDIR_POST_302);
        }
    }
    switch (method) {
    case Method::GET:     return;
    case Method::HEAD:    SetOption(handle, CURLOPT_NOBODY, 1L); return;
    case Method::POST:    return;  // CURLOPT_POSTFIELDS selects native POST behavior.
    case Method::PUT:     SetOption(handle, CURLOPT_CUSTOMREQUEST, "PUT"); return;
    case Method::PATCH:   SetOption(handle, CURLOPT_CUSTOMREQUEST, "PATCH"); return;
    case Method::Delete:  SetOption(handle, CURLOPT_CUSTOMREQUEST, "DELETE"); return;
    case Method::OPTIONS: SetOption(handle, CURLOPT_CUSTOMREQUEST, "OPTIONS"); return;
    }
    throw std::invalid_argument("Unknown HTTP method");
}

/**
 * @brief Remove HTTP line terminators and optional field whitespace.
 * @param value Raw header value.
 * @return Borrowed trimmed view.
 */
std::string_view TrimHeaderValue(std::string_view value) {
    const auto first = value.find_first_not_of(" \t\r\n");
    if (first == std::string_view::npos) {
        return {};
    }
    return value.substr(first, value.find_last_not_of(" \t\r\n") - first + 1);
}

bool IsCompleteFileStatus(long status) noexcept {
    return status >= 200 && status < 300 && status != 206;
}

void CheckFile(std::error_code error, const char* operation) {
    if (error) {
        throw Error(ErrorKind::FILE_STORAGE, std::string(operation) + ": " + error.message(), error);
    }
}

}  // namespace

std::size_t BufferedHttpResponseBytes() noexcept {
    return httpResponseBudget.Used();
}

/**
 * @brief Create the failure returned when a caller stops an HTTP request.
 * @return Exception pointer carrying ErrorKind::CANCELLED.
 */
std::exception_ptr HttpCancellation() {
    return std::make_exception_ptr(Error(ErrorKind::CANCELLED, "HTTP request cancelled"));
}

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
Transfer::Transfer(
    Method                                method,
    std::string_view                      url,
    std::string_view                      body,
    RequestOptions                        options,
    std::chrono::steady_clock::time_point deadline,
    HttpReactor&                          reactor,
    Completion                           completion)
    : method_(method),
      request_reservation_(httpRequestBudget),
      request_slot_(httpRequestSlots),
      options_(std::move(options)),
      deadline_(deadline),
      completion_(std::move(completion)),
      response_reservation_(httpResponseBudget) {
    if (!request_slot_.TryAdd(1)) {
        throw Error(ErrorKind::BACKPRESSURE, "HTTP request admission limit reached");
    }
    ReserveRequestPayload(url, body);
    url_.assign(url);
    body_.assign(body);
    if (options_.stop_token_.stop_possible()) {
        cancellation_.emplace(
            options_.stop_token_, [&reactor]() noexcept { reactor.NotifyCancellation(); });
    }
}

/**
 * @brief Reserve request storage before copying caller-owned inputs.
 * @param url Borrowed request URL.
 * @param body Borrowed request payload.
 * @throws Error If queued or active requests have used the shared budget.
 */
void Transfer::ReserveRequestPayload(std::string_view url, std::string_view body) {
    const auto reserve = [this](std::size_t bytes) {
        if (!request_reservation_.TryAdd(bytes)) {
            throw Error(ErrorKind::BACKPRESSURE, "HTTP request payload budget is full");
        }
    };
    reserve(sizeof(Transfer));
    reserve(url.size());
    reserve(body.size());
    if (const auto* download = Download()) {
        reserve(sizeof(FileDownload));
        const auto& path = download->destination.native();
        reserve(path.size() * sizeof(std::filesystem::path::value_type));
    }
    for (const auto& entry : options_.headers_) {
        reserve(sizeof(entry));
        reserve(entry.first.size());
        reserve(entry.second.size());
    }
    for (const auto& entry : options_.params_) {
        reserve(sizeof(entry));
        reserve(entry.first.size());
        reserve(entry.second.size());
    }
}

/**
 * @brief Obtain the single future associated with the promised operation.
 * @return Future carrying the operation's eventual result.
 */
std::future<Response> Transfer::GetFuture() {
    return std::get<std::promise<Response>>(completion_).get_future();
}

/**
 * @brief Borrow the configured easy handle.
 * @return Easy handle, or null before configuration.
 */
CURL* Transfer::Handle() const noexcept {
    return handle_.get();
}

/**
 * @brief Read the absolute request deadline.
 * @return Absolute steady-clock deadline.
 */
std::chrono::steady_clock::time_point Transfer::GetDeadline() const noexcept {
    return deadline_;
}

/**
 * @brief Measure the upload retained while this operation is queued.
 * @return Request body size in bytes.
 */
std::size_t Transfer::RequestBodySize() const noexcept {
    return body_.size();
}

/**
 * @brief Check whether the caller has requested cancellation.
 * @return True when the operation's stop token has been triggered.
 */
bool Transfer::StopRequested() const noexcept {
    return options_.stop_token_.stop_requested();
}

/**
 * @brief Build the easy transfer using client defaults and request overrides.
 * @param defaults Client settings to merge with the individual request.
 * @param cookies Borrowed libcurl share handle containing this client's cookies.
 * @param downloader Whether to apply the download redirect policy to every hop.
 * @throws Error If cancellation or the request deadline prevents admission.
 */
void Transfer::Configure(const ClientOptions& defaults, CURLSH* cookies, bool downloader) {
    if (StopRequested()) {
        std::rethrow_exception(HttpCancellation());
    }
    if (std::chrono::steady_clock::now() >= deadline_) {
        CheckCurl(CURLE_OPERATION_TIMEDOUT, "HTTP request timed out in the queue");
    }
    const auto url       = RequestUrl(defaults.base_url_, url_, options_.params_);
    const auto redirects = options_.follow_redirects_.value_or(defaults.follow_redirects_);
    const bool allowCrossOrigin = options_.allow_cross_origin_redirects_.value_or(
        defaults.allow_cross_origin_redirects_);
    constexpr unsigned int kMaxRedirects = 20;
    if (redirects && (downloader || !allowCrossOrigin)) {
        redirects_left_ = kMaxRedirects;
        allow_cross_origin_download_ = allowCrossOrigin;
    }
    throw_on_http_error_ = options_.throw_on_http_error_.value_or(defaults.throw_on_http_error_);
    response_body_limit_ =
        options_.max_response_body_bytes_.value_or(defaults.max_response_body_bytes_);
    response_header_budget_ = defaults.max_response_header_bytes_;

    handle_      = CreateEasyHandle();
    auto* handle = handle_.get();
    SetOption(handle, CURLOPT_ERRORBUFFER, error_buffer_.data());
    SetOption(handle, CURLOPT_URL, url.c_str());
    SetOption(handle, CURLOPT_SHARE, cookies);
    SetOption(handle, CURLOPT_COOKIEFILE, "");
    SetOption(handle, CURLOPT_NOSIGNAL, 1L);
    SetOption(handle, CURLOPT_CONNECTTIMEOUT_MS, TimeoutMilliseconds(defaults.connect_timeout_));
    SetOption(
        handle, CURLOPT_FOLLOWLOCATION, redirects && !redirects_left_ ? CURLFOLLOW_OBEYCODE : 0L);
    SetOption(handle, CURLOPT_MAXREDIRS, static_cast<long>(kMaxRedirects));
    SetOption(handle, CURLOPT_PROTOCOLS_STR, "http,https");
    SetOption(
        handle, CURLOPT_REDIR_PROTOCOLS_STR, url.starts_with("https:") ? "https" : "http,https");
    ConfigureTls(handle, defaults.ca_file_);
    SetOption(handle, CURLOPT_ACCEPT_ENCODING, "");
    SetOption(handle, CURLOPT_HEADEROPT, CURLHEADER_SEPARATE);
    SetOption(handle, CURLOPT_SUPPRESS_CONNECT_HEADERS, 1L);
    SetOption(handle, CURLOPT_WRITEFUNCTION, &Transfer::WriteBody);
    SetOption(handle, CURLOPT_WRITEDATA, this);
    SetOption(handle, CURLOPT_HEADERFUNCTION, &Transfer::WriteHeader);
    SetOption(handle, CURLOPT_HEADERDATA, this);

    for (const auto& [name, value] : defaults.headers_) {
        if (FindHeader(options_.headers_, name) == options_.headers_.end()) {
            AppendHeader(headers_, name, value);
        }
    }
    for (const auto& [name, value] : options_.headers_) {
        AppendHeader(headers_, name, value);
    }
    if (headers_) {
        SetOption(handle, CURLOPT_HTTPHEADER, headers_.get());
    }
    ConfigureMethod(handle, method_, body_);
    ConfigureRemainingTimeout();
}

/**
 * @brief Reuse the handle for an approved hop without extending the deadline.
 * @param result Result code for the detached handle.
 * @return True when the caller must reattach the handle.
 */
bool Transfer::FollowRedirect(CURLcode result) {
    const auto expected = redirect_body_skipped_ ? CURLE_WRITE_ERROR : CURLE_OK;
    if (!redirect_target_ || result != expected || callback_error_ || StopRequested()) {
        return false;
    }

    auto* handle = Handle();
    const auto status = response_.status_;
    if ((status == 303 && method_ != Method::HEAD) ||
        ((status == 301 || status == 302) && method_ == Method::POST)) {
        SetOption(handle, CURLOPT_HTTPGET, 1L);
        SetOption(handle, CURLOPT_CUSTOMREQUEST, static_cast<const char*>(nullptr));
        method_ = Method::GET;
    }
    if (!redirect_target_->same_origin && headers_) {
        SetOption(handle, CURLOPT_HTTPHEADER, static_cast<curl_slist*>(nullptr));
        headers_.reset();
    }
    SetOption(handle, CURLOPT_URL, redirect_target_->url.c_str());
    ConfigureRemainingTimeout();
    DiscardResponse();
    error_buffer_.front() = '\0';
    --*redirects_left_;
    return true;
}

/**
 * @brief Validate a manual redirect before any intermediate response body is read.
 * @return True to stop a response that may still send a body.
 */
bool Transfer::PrepareRedirect() {
    CheckCurl(curl_easy_getinfo(Handle(), CURLINFO_RESPONSE_CODE, &response_.status_));
    if (response_.status_ < 300 || response_.status_ >= 400) {
        return false;
    }
    const auto location = std::find_if(response_.headers_.begin(), response_.headers_.end(),
                                      [](const auto& field) {
                                          return !field.second.empty() &&
                                              SameHeaderName(field.first, "Location");
                                      });
    if (location == response_.headers_.end()) {
        return false;
    }
    if (*redirects_left_ == 0) {
        CheckCurl(CURLE_TOO_MANY_REDIRECTS);
    }
    char* current = nullptr;
    CheckCurl(curl_easy_getinfo(Handle(), CURLINFO_EFFECTIVE_URL, &current));
    if (!current) {
        throw Error(ErrorKind::TRANSPORT, "HTTP redirect has no source URL");
    }
    try {
        auto target = ResolveHttpRedirect(current, location->second, allow_cross_origin_download_);
        if (!target) {
            throw Error(ErrorKind::TRANSPORT, "HTTP redirect targets a disallowed URL");
        }
        redirect_target_ = std::move(target);
    } catch (const std::invalid_argument&) {
        throw Error(ErrorKind::TRANSPORT, "Invalid HTTP redirect URL");
    }

    // Let known empty responses complete normally so libcurl can reuse their connections.
    redirect_body_skipped_ = method_ != Method::HEAD && response_.status_ != 304 &&
        (response_.Header("Content-Length") != "0" || !response_.Header("Transfer-Encoding").empty());
    return redirect_body_skipped_;
}

/**
 * @brief Apply the budget remaining across queue time and all redirect hops.
 */
void Transfer::ConfigureRemainingTimeout() {
    const auto timeout =
        std::chrono::ceil<std::chrono::milliseconds>(deadline_ - std::chrono::steady_clock::now());
    if (timeout.count() <= 0) {
        CheckCurl(CURLE_OPERATION_TIMEDOUT, "HTTP request deadline expired");
    }
    SetOption(Handle(), CURLOPT_TIMEOUT_MS, TimeoutMilliseconds(timeout));
}

/**
 * @brief Publish the response or report a rejected HTTP status.
 * @param result Final libcurl result code.
 * @param cookieFailure Persistence failure to report if the transfer otherwise succeeds.
 * @throws Error If the transfer, status policy or cookie storage fails.
 * @throws std::exception If a libcurl write callback recorded a parsing or allocation failure.
 */
void Transfer::Complete(CURLcode result, const std::exception_ptr& cookieFailure) {
    if (callback_error_) {
        std::rethrow_exception(callback_error_);
    }
    CheckCurl(result, error_buffer_.data());
    CheckCurl(curl_easy_getinfo(Handle(), CURLINFO_RESPONSE_CODE, &response_.status_));
    char* effectiveUrl = nullptr;
    CheckCurl(curl_easy_getinfo(Handle(), CURLINFO_EFFECTIVE_URL, &effectiveUrl));
    if (effectiveUrl) {
        const std::string_view url(effectiveUrl);
        ReserveResponsePayload(url.size());
        response_.url_ = url;
    }
    auto response = std::exchange(response_, {});
    response_reservation_.Reset();
    ReleaseRequest();
    auto* download = Download();
    if (download ? !IsCompleteFileStatus(response.status_)
                 : throw_on_http_error_ && (response.status_ < 200 || response.status_ >= 300)) {
        const char* operation = download ? "HTTP file download" : "HTTP request";
        auto message = std::string(operation) + " returned " + std::to_string(response.status_);
        throw Error(ErrorKind::HTTP, message, 0, std::move(response));
    }
    if (cookieFailure) {
        std::rethrow_exception(cookieFailure);
    }
    if (download) {
        CheckDownloadDeadline();
        auto& writer = DownloadWriter(*download);
        CheckFile(writer.Flush(), "Sync HTTP download");
        CheckDownloadDeadline();
        CheckFile(writer.Publish(), "Publish HTTP download");
        download->writer.reset();
        download->promise.set_value();
        return;
    }
    if (auto* promise = std::get_if<std::promise<Response>>(&completion_)) {
        promise->set_value(std::move(response));
    } else if (auto* handler = std::get_if<ResultHandler>(&completion_)) {
        (*handler)(std::move(response), {});
    } else {
        std::get<std::shared_ptr<HttpCompletion>>(completion_)->Complete(std::move(response));
    }
}

/**
 * @brief Complete the operation through its error path.
 * @param error Original exception to deliver to the caller.
 */
void Transfer::Fail(std::exception_ptr error) {
    ReleaseRequest();
    DiscardResponse();
    if (auto* download = Download()) {
        download->writer.reset();
        download->promise.set_exception(std::move(error));
    } else if (auto* promise = std::get_if<std::promise<Response>>(&completion_)) {
        promise->set_exception(std::move(error));
    } else if (auto* handler = std::get_if<ResultHandler>(&completion_)) {
        (*handler)({}, std::move(error));
    } else {
        std::get<std::shared_ptr<HttpCompletion>>(completion_)->Fail(std::move(error));
    }
}

/**
 * @brief Release request inputs after libcurl has finished borrowing them.
 */
void Transfer::ReleaseRequest() noexcept {
    handle_.reset();
    headers_.reset();
    std::string{}.swap(url_);
    std::string{}.swap(body_);
    Headers{}.swap(options_.headers_);
    QueryParams{}.swap(options_.params_);
    request_reservation_.Reset();
    request_slot_.Reset();
}

/**
 * @brief Charge incoming response data before copying it.
 * @param bytes Additional response payload in bytes.
 * @throws Error If concurrent HTTP transfers have used the shared response budget.
 */
void Transfer::ReserveResponsePayload(std::size_t bytes) {
    if (!response_reservation_.TryAdd(bytes)) {
        throw Error(ErrorKind::BACKPRESSURE, "HTTP receive payload budget is full");
    }
}

/**
 * @brief Drop buffered response data and return its budget.
 */
void Transfer::DiscardResponse() noexcept {
    response_ = {};
    response_reservation_.Reset();
    redirect_target_.reset();
    redirect_body_skipped_ = false;
}

Transfer::FileDownload* Transfer::Download() noexcept {
    const auto* file = std::get_if<std::unique_ptr<FileDownload>>(&completion_);
    return file ? file->get() : nullptr;
}

XOS::Common::AtomicFileWriter& Transfer::DownloadWriter(FileDownload& download) {
    if (!download.writer) {
        auto writer = XOS::Common::AtomicFileWriter::Open(download.destination);
        if (!writer) {
            CheckFile(writer.GetError(), "Open HTTP download staging file");
        }
        download.writer.emplace(std::move(writer).GetValue());
    }
    return *download.writer;
}

void Transfer::CheckDownloadDeadline() const {
    if (StopRequested()) {
        std::rethrow_exception(HttpCancellation());
    }
    if (std::chrono::steady_clock::now() >= deadline_) {
        CheckCurl(CURLE_OPERATION_TIMEDOUT, "HTTP download deadline expired");
    }
}

/**
 * @brief Append a libcurl response body chunk.
 * @param data Input bytes borrowed for the duration of the call.
 * @param size Size of one libcurl callback element in bytes.
 * @param count Number of elements supplied by libcurl.
 * @param context Pointer to the transfer owning the callback buffers.
 * @return Accepted byte count or CURL_WRITEFUNC_ERROR to abort the transfer.
 */
std::size_t
Transfer::WriteBody(char* data, std::size_t size, std::size_t count, void* context) noexcept {
    auto&      transfer = *static_cast<Transfer*>(context);
    const auto bytes    = size * count;
    try {
        auto* download = transfer.Download();
        if (download) {
            auto& status = transfer.response_.status_;
            if (!status) {
                CheckCurl(curl_easy_getinfo(transfer.Handle(), CURLINFO_RESPONSE_CODE, &status));
            }
            if (!IsCompleteFileStatus(status) || bytes == 0) {
                return bytes;
            }
            transfer.CheckDownloadDeadline();
        }
        // libcurl delivers decompressed bytes here when automatic decoding is enabled.
        const auto received = download ? download->bytes : transfer.response_.body_.size();
        if (bytes > transfer.response_body_limit_ - received) {
            throw Error(
                ErrorKind::RESPONSE_TOO_LARGE, "HTTP response exceeded its body byte limit");
        }
        if (download) {
            auto& writer = DownloadWriter(*download);
            CheckFile(writer.Write({reinterpret_cast<const std::uint8_t*>(data), bytes}),
                      "Write HTTP download");
            download->bytes += bytes;
        } else {
            transfer.ReserveResponsePayload(bytes);
            transfer.response_.body_.append(data, bytes);
        }
        return bytes;
    } catch (...) {
        transfer.callback_error_ = std::current_exception();
        return CURL_WRITEFUNC_ERROR;
    }
}

/**
 * @brief Collect header fields and reset response data at a new status line.
 * @param data Input bytes borrowed for the duration of the call.
 * @param size Size of one libcurl callback element in bytes.
 * @param count Number of elements supplied by libcurl.
 * @param context Pointer to the transfer owning the callback buffers.
 * @return Accepted byte count or CURL_WRITEFUNC_ERROR to abort the transfer.
 */
std::size_t
Transfer::WriteHeader(char* data, std::size_t size, std::size_t count, void* context) noexcept {
    auto&                  transfer = *static_cast<Transfer*>(context);
    const std::string_view line(data, size * count);
    try {
        const auto colon = line.find(':');
        if (colon != std::string_view::npos &&
            SameHeaderName(line.substr(0, colon), "Set-Cookie")) {
            transfer.received_cookie_ = true;
        }
        if (line.size() > transfer.response_header_budget_) {
            throw Error(
                ErrorKind::RESPONSE_TOO_LARGE, "HTTP response exceeded its header byte limit");
        }
        transfer.response_header_budget_ -= line.size();
        if (line.starts_with("HTTP/")) {
            // A redirect, retry or interim status starts a new response.
            if (const auto* download = transfer.Download(); download && download->writer) {
                throw Error(ErrorKind::TRANSPORT, "New HTTP response after file data");
            }
            transfer.DiscardResponse();
        } else if (transfer.redirects_left_ && (line == "\r\n" || line == "\n")) {
            if (transfer.PrepareRedirect()) {
                return CURL_WRITEFUNC_ERROR;
            }
        } else if (colon != std::string_view::npos) {
            const auto name  = line.substr(0, colon);
            const auto value = TrimHeaderValue(line.substr(colon + 1));
            transfer.ReserveResponsePayload(
                sizeof(Headers::value_type) + name.size() + value.size());
            transfer.response_.headers_.emplace_back(name, value);
        }
        return line.size();
    } catch (...) {
        transfer.callback_error_ = std::current_exception();
        return CURL_WRITEFUNC_ERROR;
    }
}

}  // namespace Net::Detail
