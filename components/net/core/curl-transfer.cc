/**
 * @file curl-transfer.cc
 * @brief Shared timeout, cancellation and trust setup for libcurl transports.
 */

#include "curl-transfer.h"
#include "error.h"
#include <common/strings/ascii.h>

#include <algorithm>
#include <limits>

namespace Net::Detail {
namespace {

/**
 * @brief Cancel a libcurl transfer when the stop token is set.
 * @param context Borrowed stop token.
 * @param downloadSize Expected download bytes, supplied by libcurl.
 * @param downloaded Received bytes, supplied by libcurl.
 * @param uploadSize Expected upload bytes, supplied by libcurl.
 * @param uploaded Sent bytes, supplied by libcurl.
 * @return Nonzero when cancellation was requested.
 */
int StopProgress(
    void*                       context,
    [[maybe_unused]] curl_off_t downloadSize,
    [[maybe_unused]] curl_off_t downloaded,
    [[maybe_unused]] curl_off_t uploadSize,
    [[maybe_unused]] curl_off_t uploaded) noexcept {
    return static_cast<const Net::StopToken*>(context)->stop_requested();
}

}  // namespace

/**
 * @brief Check file and message transfer limits and credentials.
 * @param options Configured transfer options.
 * @throws std::invalid_argument If a limit or credential is invalid.
 */
void ValidateTransferOptions(const TransferOptions& options) {
    TimeoutMilliseconds(options.connect_timeout_);
    TimeoutMilliseconds(options.timeout_);
    if (options.max_bytes_ == 0 ||
        options.max_bytes_ > static_cast<std::uintmax_t>(std::numeric_limits<curl_off_t>::max()) ||
        std::any_of(options.username_.begin(), options.username_.end(), XOS::Common::IsAsciiControl) ||
        options.password_.find('\0') != std::string::npos ||
        options.key_passphrase_.find('\0') != std::string::npos) {
        throw std::invalid_argument("Invalid transfer byte limit or credentials");
    }
}

/**
 * @brief Configure a secure or explicitly enabled plaintext transfer.
 * @param options Transfer limits, credentials and trust.
 * @param url Absolute service URL.
 * @param protocols Comma-separated protocol allowlist.
 * @param stop Token borrowed for the transfer's lifetime.
 * @param error Error buffer that outlives the returned handle.
 * @return Configured easy handle.
 */
EasyHandle ConfigureTransfer(
    const TransferOptions& options,
    const std::string&     url,
    const char*            protocols,
    const Net::StopToken& stop,
    char*                  error) {
    if (stop.stop_requested()) {
        throw Error(ErrorKind::CANCELLED, "Transfer cancelled");
    }
    RequireAsyncDns();
    auto  handle = CreateEasyHandle();
    auto* easy   = handle.get();
    SetOption(easy, CURLOPT_URL, url.c_str());
    SetOption(easy, CURLOPT_PROTOCOLS_STR, protocols);
    SetOption(easy, CURLOPT_ERRORBUFFER, error);
    SetOption(easy, CURLOPT_NOSIGNAL, 1L);
    SetOption(easy, CURLOPT_TIMEOUT_MS, TimeoutMilliseconds(options.timeout_));
    SetOption(easy, CURLOPT_CONNECTTIMEOUT_MS, TimeoutMilliseconds(options.connect_timeout_));
    SetOption(easy, CURLOPT_SERVER_RESPONSE_TIMEOUT_MS, TimeoutMilliseconds(options.timeout_));
    SetOption(easy, CURLOPT_MAXFILESIZE_LARGE, static_cast<curl_off_t>(options.max_bytes_));
    ConfigureTls(easy, options.ca_file_);
    if (!options.username_.empty()) {
        SetOption(easy, CURLOPT_USERNAME, options.username_.c_str());
        SetOption(easy, CURLOPT_PASSWORD, options.password_.c_str());
    }
    if (stop.stop_possible()) {
        SetOption(easy, CURLOPT_NOPROGRESS, 0L);
        SetOption(easy, CURLOPT_XFERINFOFUNCTION, &StopProgress);
        SetOption(easy, CURLOPT_XFERINFODATA, &stop);
    }
    return handle;
}

/**
 * @brief Categorize a transfer result.
 * @param result libcurl transfer result.
 * @param error Error buffer.
 * @param stop Cancellation token.
 * @throws Error If the transfer did not complete.
 */
void CheckTransferResult(CURLcode result, const char* error, const Net::StopToken& stop) {
    if (result == CURLE_ABORTED_BY_CALLBACK && stop.stop_requested()) {
        throw Error(ErrorKind::CANCELLED, "Transfer cancelled", result);
    }
    if (result == CURLE_FILESIZE_EXCEEDED) {
        throw Error(ErrorKind::RESPONSE_TOO_LARGE, "Transfer exceeded the byte limit", result);
    }
    CheckCurl(result, error);
}

}  // namespace Net::Detail
