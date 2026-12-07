/**
 * @file error.h
 * @brief Identifies unavailable loader features separately from operation failures.
 */

#ifndef XOS_DLL_ERROR_H
#define XOS_DLL_ERROR_H

#include <string>
#include <string_view>

namespace XOS::Dll {

/**
 * @brief Portable status for an unsuccessful library operation.
 */
enum class ErrorCode {
    /**
     * @brief The operation is available but failed.
     */
    FAILED,

    /**
     * @brief The target or its native loader does not provide the requested capability.
     */
    UNSUPPORTED,
};

/**
 * @brief Owns a portable status and a diagnostic suitable for logging.
 */
struct Error {
    /**
     * @brief Portable reason a request failed.
     */
    ErrorCode code_;

    /**
     * @brief Diagnostic with any available native loader detail.
     */
    std::string message_;

    /**
     * @brief Copy the diagnostic for a failed operation.
     * @param message Human-readable failure detail.
     */
    explicit Error(std::string_view message) : Error(ErrorCode::FAILED, message) {
    }

    /**
     * @brief Copy the diagnostic and record its portable status.
     * @param code Portable reason a request failed.
     * @param message Human-readable failure detail.
     */
    Error(ErrorCode code, std::string_view message) : code_(code), message_(message) {
    }
};

}  // namespace XOS::Dll

#endif  // XOS_DLL_ERROR_H
