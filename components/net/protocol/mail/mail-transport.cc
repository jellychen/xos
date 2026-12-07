/**
 * @file mail-transport.cc
 * @brief Configures mail sessions and buffers received data.
 */

#include "mail-transport.h"
#include "../../core/io-payload.h"
#include "../../core/io-wait.h"
#include <common/strings/ascii.h>

#include <algorithm>

namespace Net::Detail {
namespace {

/**
 * @brief Abort a libcurl transfer when the caller requests cancellation.
 * @param context Borrowed stop token for the duration of the transfer.
 * @param downloadTotal Expected download size supplied by libcurl.
 * @param downloaded Downloaded bytes supplied by libcurl.
 * @param uploadTotal Expected upload size supplied by libcurl.
 * @param uploaded Uploaded bytes supplied by libcurl.
 * @return Nonzero if the transfer should stop.
 */
int CheckStop(
    void*      context,
    curl_off_t downloadTotal,
    curl_off_t downloaded,
    curl_off_t uploadTotal,
    curl_off_t uploaded) noexcept {
    static_cast<void>(downloadTotal);
    static_cast<void>(downloaded);
    static_cast<void>(uploadTotal);
    static_cast<void>(uploaded);
    return static_cast<const Net::StopToken*>(context)->stop_requested();
}

/**
 * @brief Owns a bounded response and any failure raised inside libcurl's write callback.
 */
struct Download {
    /**
     * @brief Maximum number of bytes the callback may retain.
     */
    std::size_t limit_;

    /**
     * @brief Raw response bytes accumulated so far.
     */
    std::string data_;

    /**
     * @brief Preserved exception when the write callback aborts.
     */
    std::exception_ptr failure_;

    /**
     * @brief Shared space charged to this response until delivery.
     */
    Detail::PayloadReservation reservation_{Detail::IoPayloadBudget()};
};

/**
 * @brief Append downloaded bytes without throwing through a C callback.
 * @param data Borrowed input buffer.
 * @param size Size of one buffer element.
 * @param count Number of elements.
 * @param context Transfer-local bounded response.
 * @return Bytes accepted, or a libcurl write error sentinel.
 */
std::size_t WriteMessage(char* data, std::size_t size, std::size_t count, void* context) noexcept {
    auto&      download = *static_cast<Download*>(context);
    const auto bytes    = size * count;
    try {
        if (bytes > download.limit_ - download.data_.size()) {
            throw Error(
                ErrorKind::RESPONSE_TOO_LARGE, "Mail response exceeded the configured byte limit");
        }
        if (!download.reservation_.TryAdd(bytes)) {
            throw Error(ErrorKind::BACKPRESSURE, "Mail response payload budget reached");
        }
        download.data_.append(data, bytes);
        return bytes;
    } catch (...) {
        download.failure_ = std::current_exception();
        return CURL_WRITEFUNC_ERROR;
    }
}

}  // namespace

/**
 * @brief Reject line breaks, null bytes and other control bytes in command fields.
 * @param field Value destined for a libcurl mail command or credential option.
 * @throws std::invalid_argument If the field contains a control byte.
 */
void ValidateField(std::string_view field) {
    if (std::any_of(field.begin(), field.end(), XOS::Common::IsAsciiControl)) {
        throw std::invalid_argument("Invalid control byte in a mail field");
    }
}

/**
 * @brief Join a server origin with a mail protocol path.
 * @param origin Validated origin for this operation.
 * @param path Protocol-specific path without its first slash.
 * @return Complete absolute URL.
 * @throws std::invalid_argument If the service endpoint is not configured.
 */
std::string MailUrl(std::string_view origin, std::string_view path) {
    if (origin.empty()) {
        throw std::invalid_argument("Mail service endpoint is not configured");
    }
    std::string url(origin);
    if (!url.ends_with('/')) {
        url.push_back('/');
    }
    url.append(path);
    return url;
}

/**
 * @brief Configure one independent mail transfer with TLS and timeout settings.
 * @param options Shared immutable account settings.
 * @param protocols Allowed plaintext and TLS schemes for the chosen protocol.
 * @param stop Stop token borrowed for the transfer's lifetime.
 * @param error Buffer to receive the libcurl diagnostic.
 * @return Configured easy handle.
 */
EasyHandle ConfigureMail(
    const MailOptions&     options,
    const char*            protocols,
    const Net::StopToken& stop,
    char*                  error) {
    if (stop.stop_requested()) {
        throw Error(ErrorKind::CANCELLED, "Mail transfer cancelled");
    }
    Detail::RequireAsyncDns();
    auto  handle = Detail::CreateEasyHandle();
    auto* easy   = handle.get();
    SetOption(easy, CURLOPT_ERRORBUFFER, error);
    SetOption(easy, CURLOPT_PROTOCOLS_STR, protocols);
    SetOption(easy, CURLOPT_NOSIGNAL, 1L);
    SetOption(
        easy, CURLOPT_CONNECTTIMEOUT_MS, Detail::TimeoutMilliseconds(options.connect_timeout_));
    SetOption(easy, CURLOPT_TIMEOUT_MS, Detail::TimeoutMilliseconds(options.timeout_));
    SetOption(
        easy,
        CURLOPT_USE_SSL,
        static_cast<long>(options.require_tls_ ? CURLUSESSL_ALL : CURLUSESSL_NONE));
    Detail::ConfigureTls(easy, options.ca_file_);
    if (!options.username_.empty()) {
        SetOption(easy, CURLOPT_USERNAME, options.username_.c_str());
        SetOption(easy, CURLOPT_PASSWORD, options.password_.c_str());
    }
    if (stop.stop_possible()) {
        SetOption(easy, CURLOPT_NOPROGRESS, 0L);
        SetOption(easy, CURLOPT_XFERINFOFUNCTION, &CheckStop);
        SetOption(easy, CURLOPT_XFERINFODATA, &stop);
    }
    return handle;
}

/**
 * @brief Interpret the libcurl result after an SMTP, IMAP or POP3 transfer.
 * @param result Easy-interface transfer status.
 * @param error libcurl diagnostic buffer.
 * @param stop Stop token associated with the transfer.
 * @throws Error If the transfer failed or was cancelled.
 */
void CheckMailTransfer(CURLcode result, const char* error, const Net::StopToken& stop) {
    if (result == CURLE_ABORTED_BY_CALLBACK && stop.stop_requested()) {
        throw Error(ErrorKind::CANCELLED, "Mail transfer cancelled", result);
    }
    Detail::CheckCurl(result, error);
}

/**
 * @brief Read a mail response on the shared reactor.
 * @param options Shared account settings that also own the origin.
 * @param origin Borrowed server origin owned by options.
 * @param protocols Curl protocol allowlist for this service.
 * @param path Owned request path without the first slash.
 * @param stop Optional cancellation token.
 * @return Task that returns raw mail response bytes.
 */
IoTask<std::string> ReceiveMail(
    std::shared_ptr<const MailOptions> options,
    std::string_view                   origin,
    const char*                        protocols,
    std::string                        path,
    Net::StopToken                    stop) {
    char       error[CURL_ERROR_SIZE]{};
    Download   download{options->max_message_bytes_, {}, {}};
    auto       transfer = ConfigureMail(*options, protocols, stop, error);
    const auto url      = MailUrl(origin, path);
    SetOption(transfer.get(), CURLOPT_URL, url.c_str());
    SetOption(transfer.get(), CURLOPT_WRITEFUNCTION, &WriteMessage);
    SetOption(transfer.get(), CURLOPT_WRITEDATA, &download);
    const auto result = (co_await Detail::AwaitCurl(transfer.get())).first;
    if (download.failure_) {
        std::rethrow_exception(download.failure_);
    }
    CheckMailTransfer(result, error, stop);
    co_return std::move(download.data_);
}

}  // namespace Net::Detail
