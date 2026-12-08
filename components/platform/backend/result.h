/**
 * @file result.h
 * @brief Defines system operation results, errors and availability.
 */

#ifndef NXR_PLATFORM_RESULT_H
#define NXR_PLATFORM_RESULT_H

#include <string>
#include <variant>

namespace XOS::Platform {

/**
 * @brief Reports whether the platform can perform an operation now.
 */
enum class Availability {
    /**
     * @brief The operation is currently usable.
     */
    AVAILABLE,
    /**
     * @brief The operation needs user authorization.
     */
    AUTHORIZATION_REQUIRED,
    /**
     * @brief The platform implements the operation but its service is unavailable.
     */
    UNAVAILABLE,
    /**
     * @brief The platform does not provide this operation.
     */
    UNSUPPORTED,

    /**
     * @name Source compatibility with earlier enum spellings
     */
    /// @{
    Available             = AVAILABLE,
    AuthorizationRequired = AUTHORIZATION_REQUIRED,
    Unavailable           = UNAVAILABLE,
    Unsupported           = UNSUPPORTED,
    /// @}
};

/**
 * @brief Classifies an operation failure returned by the system backend.
 */
enum class ErrorCode {
    /**
     * @brief The input does not satisfy the operation contract.
     */
    INVALID_ARGUMENT,
    /**
     * @brief The operating system denied access.
     */
    PERMISSION_DENIED,
    /**
     * @brief A required system service or state is unavailable.
     */
    UNAVAILABLE,
    /**
     * @brief The operation is unsupported on the current platform.
     */
    UNSUPPORTED,
    /**
     * @brief A native system call failed.
     */
    SYSTEM_ERROR,
    /**
     * @brief The operation was cancelled.
     */
    CANCELLED,
    /**
     * @brief The requested resource is already assigned.
     */
    CONFLICT,
    /**
     * @brief A configured or operating-system resource limit prevented completion.
     */
    RESOURCE_EXHAUSTED,

    /**
     * @name Source compatibility with earlier enum spellings
     */
    /// @{
    InvalidArgument  = INVALID_ARGUMENT,
    PermissionDenied = PERMISSION_DENIED,
    Unavailable      = UNAVAILABLE,
    Unsupported      = UNSUPPORTED,
    SystemError      = SYSTEM_ERROR,
    Cancelled        = CANCELLED,
    /// @}
};

/**
 * @brief Describes a backend operation that could not complete.
 */
struct Error {
    /**
     * @brief Portable failure category.
     */
    ErrorCode code_;
    /**
     * @brief UTF-8 diagnostic from the backend or operating system.
     */
    std::string message_;

    /**
     * @brief Compares failure categories and diagnostics.
     * @param other Error to compare with this one.
     * @return True when both fields match.
     */
    bool operator==(const Error& other) const = default;
};

/**
 * @brief Contains the operation's typed output or its failure.
 * @tparam T Type of a successful result.
 */
template <class T>
using Result = std::variant<T, Error>;

/**
 * @brief Reports success or failure for actions without an output value.
 */
using ActionResult = Result<std::monostate>;

}  // namespace XOS::Platform

#endif  // NXR_PLATFORM_RESULT_H
