/**
 * @file curl-support.h
 * @brief Internal libcurl handle lifetime and error handling.
 */

#ifndef NXR_NET_DETAIL_CURL_SUPPORT_H
#define NXR_NET_DETAIL_CURL_SUPPORT_H

#include <curl/curl.h>

#include <chrono>
#include <filesystem>
#include <memory>
#include <string_view>

namespace Net::Detail {

using EasyHandle  = std::unique_ptr<CURL, decltype(&curl_easy_cleanup)>;
using MultiHandle = std::unique_ptr<CURLM, decltype(&curl_multi_cleanup)>;
using ShareHandle = std::unique_ptr<CURLSH, decltype(&curl_share_cleanup)>;

/**
 * @brief Initialize libcurl once for all transports.
 * @throws Error If libcurl global initialization fails.
 */
void InitializeCurl();

/**
 * @brief Validate the libcurl version and c-ares resolver support.
 * @throws Error If the linked libcurl lacks the required version or resolver.
 */
void RequireAsyncDns();

/**
 * @brief Keep SIGPIPE from closed sockets local to the current I/O worker.
 * @throws Error If configuring POSIX thread signals fails.
 */
void ConfigureWorkerSignals();

/**
 * @brief Check the schemes registered by the linked library.
 * @param scheme Lowercase protocol name.
 * @return True if libcurl supports the scheme.
 * @throws Error If global initialization fails.
 */
[[nodiscard]] bool HasCurlProtocol(std::string_view scheme);

/**
 * @brief Verify that the linked libcurl includes a required protocol.
 * @param scheme Lowercase protocol name.
 * @throws Error If the linked libcurl does not support the protocol.
 */
void RequireProtocol(std::string_view scheme);

/**
 * @brief Allocate an owning libcurl easy handle.
 * @return Owning handle that cleans up the easy transfer on destruction.
 * @throws Error If libcurl cannot allocate the easy handle.
 */
EasyHandle CreateEasyHandle();

/**
 * @brief Translate a non-success easy-interface result into a Net error.
 * @param code Result code from the corresponding libcurl interface.
 * @param message Optional libcurl diagnostic message backing a failed transfer.
 * @throws Error If the supplied status is not CURLE_OK.
 */
void CheckCurl(CURLcode code, const char* message = nullptr);

/**
 * @brief Translate a non-success Multi result into a Net error.
 * @param code Result code from the corresponding libcurl interface.
 * @throws Error If the supplied status is not CURLM_OK.
 */
void CheckMulti(CURLMcode code);

/**
 * @brief Translate a non-success share result into a Net error.
 * @param code Result code from the corresponding libcurl interface.
 * @throws Error If the supplied status is not CURLSHE_OK.
 */
void CheckShare(CURLSHcode code);

/**
 * @brief Resolve an optional trust or key file before a background worker uses it.
 * @param path Empty, or a native filesystem path with no embedded NUL.
 * @return Empty or an absolute filesystem path.
 */
[[nodiscard]] std::filesystem::path ResolveTrustFile(std::filesystem::path path);

/**
 * @brief Require TLS name and chain verification and apply an optional CA bundle.
 * @param handle Borrowed libcurl easy handle.
 * @param caFile Optional PEM CA bundle; an empty path uses the TLS backend's default trust.
 * @throws Error If libcurl rejects the TLS options.
 */
void ConfigureTls(CURL* handle, const std::filesystem::path& caFile);

/**
 * @brief Validate a timeout for libcurl's millisecond options.
 * @param timeout Operation time budget in milliseconds.
 * @return Positive timeout representable by libcurl's long option type.
 * @throws std::invalid_argument If the timeout is outside the supported positive range.
 */
long TimeoutMilliseconds(std::chrono::milliseconds timeout);

/**
 * @brief Create a monotonic deadline for a positive timeout.
 * @param timeout Operation time budget in milliseconds.
 * @return Monotonic time point for the end of the timeout.
 * @throws std::invalid_argument If the timeout is outside the supported positive range.
 */
std::chrono::steady_clock::time_point Deadline(std::chrono::milliseconds timeout);

/**
 * @brief Configure a libcurl easy handle and report a failure.
 * @param handle Borrowed libcurl easy handle.
 * @param option libcurl easy option to set.
 * @param value Value to configure for the supplied easy option.
 * @throws Error If libcurl rejects the option.
 */
template <typename Value>
void SetOption(CURL* handle, CURLoption option, Value value) {
    CheckCurl(curl_easy_setopt(handle, option, value));
}

}  // namespace Net::Detail

#endif  // NXR_NET_DETAIL_CURL_SUPPORT_H
