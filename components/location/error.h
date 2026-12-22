/**
 * @file error.h
 * @brief Defines location failures and their descriptions.
 */

#ifndef XOS_LOCATION_ERROR_H
#define XOS_LOCATION_ERROR_H

#include "common/types/result.h"

#include <string_view>

namespace XOS::Location {

// WinSvc.h declares SERVICE_DISABLED as a macro. Preserve the caller's definition.
#if defined(_WIN32)
#pragma push_macro("SERVICE_DISABLED")
#undef SERVICE_DISABLED
#endif

/**
 * @brief Identifies why a location request could not produce a fix.
 */
enum class Error {
    /**
     * @brief The system or build lacks the requested location source.
     */
    UNSUPPORTED,
    /**
     * @brief A request option or callback is invalid.
     */
    INVALID_ARGUMENT,
    /**
     * @brief The application must obtain location permission.
     */
    PERMISSION_REQUIRED,
    /**
     * @brief The user or system policy denied location access.
     */
    PERMISSION_DENIED,
    /**
     * @brief Location services or the selected provider are turned off.
     */
    SERVICE_DISABLED,
    /** @brief Equivalent spelling usable after including Windows headers. */
    LOCATION_SERVICE_DISABLED = SERVICE_DISABLED,
    /**
     * @brief The configured provider or its service is unavailable.
     */
    PROVIDER_UNAVAILABLE,
    /**
     * @brief The source returned malformed or unusable data.
     */
    INVALID_DATA,
    /**
     * @brief The request deadline expired before a usable fix arrived.
     */
    TIMED_OUT,
    /**
     * @brief The caller cancelled the request.
     */
    CANCELLED,
    /**
     * @brief Completion requires an event loop that a blocking call would prevent from running.
     */
    WOULD_BLOCK,
    /**
     * @brief The platform or application provider failed unexpectedly.
     */
    PLATFORM_ERROR,
};

#if defined(_WIN32)
#pragma pop_macro("SERVICE_DISABLED")
#endif

/**
 * @brief Describe a failure in English.
 * @param error Failure to describe.
 * @return A static message suitable for logs and diagnostics.
 */
[[nodiscard]] std::string_view DescribeError(Error error) noexcept;

/**
 * @brief Describe a failed request without accessing the error on success.
 * @tparam Value Successful request payload.
 * @param result Completed request result.
 * @return Error message or an empty view on success.
 */
template <class Value>
[[nodiscard]] std::string_view DescribeError(const Common::Result<Value, Error>& result) noexcept {
    return result ? std::string_view{} : DescribeError(result.GetError());
}

}  // namespace XOS::Location

#endif  // XOS_LOCATION_ERROR_H
