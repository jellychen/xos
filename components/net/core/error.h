/**
 * @file error.h
 * @brief Network operation failure and its diagnostic details.
 */

#ifndef NXR_NET_CORE_ERROR_H
#define NXR_NET_CORE_ERROR_H

#include "error-kind.h"
#include "protocol/http/response.h"

#include <optional>
#include <stdexcept>
#include <string>
#include <system_error>

namespace Net {

/**
 * @brief An operation failure with its category and any available HTTP response.
 */
class Error final : public std::runtime_error {
public:

    /**
     * @brief Construct a failure with its category, diagnostic and optional response.
     * @param kind Failure category.
     * @param message Diagnostic text copied into the exception.
     * @param curlCode libcurl easy status code, or zero if unavailable.
     * @param response Optional server response associated with the failure.
     */
    Error(
        ErrorKind               kind,
        const std::string&      message,
        int                     curlCode = 0,
        std::optional<Response> response = std::nullopt);

    /**
     * @brief Construct a failure that preserves an operating system error.
     * @param kind Failure category.
     * @param message Diagnostic text copied into the exception.
     * @param systemCode Error preserving the originating category and numeric value.
     */
    Error(ErrorKind kind, const std::string& message, std::error_code systemCode);

    /**
     * @brief Categorize the operation failure for the caller.
     * @return The category supplied when the error was constructed.
     */
    [[nodiscard]] ErrorKind Kind() const noexcept;

    /**
     * @brief Return the libcurl easy error code, or zero if unavailable.
     * @return A libcurl easy status code, or zero if none is associated.
     */
    [[nodiscard]] int CurlCode() const noexcept;

    /**
     * @brief Read the system error associated with a failed socket or file operation.
     * @return System error, or a default error code when none is available.
     */
    [[nodiscard]] std::error_code SystemCode() const noexcept;

    /**
     * @brief Borrow the response associated with an HTTP status error, if present.
     * @return Borrowed response, or null if the failure has no HTTP response.
     */
    [[nodiscard]] const Response* GetResponse() const noexcept;

    /** @brief Return the HTTP status if the failure carries a server response. */
    [[nodiscard]] std::optional<long> Status() const noexcept;

private:

    /**
     * @brief Category reported for this failure.
     */
    ErrorKind kind_;

    /**
     * @brief Associated libcurl status or zero.
     */
    int curl_code_;

    /**
     * @brief Response retained for the active request or HTTP status error.
     */
    std::optional<Response> response_;

    /**
     * @brief System error recorded at the failure site, if available.
     */
    std::error_code system_code_;
};

}  // namespace Net

#endif  // NXR_NET_CORE_ERROR_H
