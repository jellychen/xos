/**
 * @file error.cc
 * @brief Exposes network failure categories and their diagnostic details.
 */

#include "error.h"

#include <utility>

namespace Net {

/**
 * @brief Construct a failure with its category, diagnostic and optional response.
 * @param kind Failure category.
 * @param message Diagnostic text copied into the exception.
 * @param curlCode libcurl easy status code, or zero if unavailable.
 * @param response Optional server response associated with the failure.
 */
Error::Error(
    ErrorKind               kind,
    const std::string&      message,
    int                     curlCode,
    std::optional<Response> response)
    : std::runtime_error(message),
      kind_(kind),
      curl_code_(curlCode),
      response_(std::move(response)) {
}

/**
 * @brief Retain the category and value supplied by a failed system operation.
 * @param kind Failure category.
 * @param message Diagnostic text copied into the exception.
 * @param systemCode Error preserving the originating category and numeric value.
 */
Error::Error(ErrorKind kind, const std::string& message, std::error_code systemCode)
    : std::runtime_error(message), kind_(kind), curl_code_(0), system_code_(systemCode) {
}

/**
 * @brief Categorize the operation failure for the caller.
 * @return The category supplied when the error was constructed.
 */
ErrorKind Error::Kind() const noexcept {
    return kind_;
}

/**
 * @brief Return the libcurl easy error code, or zero if unavailable.
 * @return A libcurl easy status code, or zero if none is associated.
 */
int Error::CurlCode() const noexcept {
    return curl_code_;
}

/**
 * @brief Read the system error saved at the failure site.
 * @return System error, or a default error code when none was recorded.
 */
std::error_code Error::SystemCode() const noexcept {
    return system_code_;
}

/**
 * @brief Borrow the response associated with an HTTP status error, if present.
 * @return Borrowed response, or null if the failure has no HTTP response.
 */
const Response* Error::GetResponse() const noexcept {
    return response_ ? &*response_ : nullptr;
}

std::optional<long> Error::Status() const noexcept {
    return response_ ? std::optional<long>{response_->status_} : std::nullopt;
}

}  // namespace Net
