/**
 * @file result.h
 * @brief Defines the result type for local IPC operations.
 */

#ifndef XOS_IPC_RESULT_H
#define XOS_IPC_RESULT_H

#include <common/types/result.h>

#include <string_view>
#include <system_error>

namespace XOS::Ipc {

/**
 * @brief Owns a result or an error code. Unsupported targets report operation_not_supported.
 */
template <class T>
using Result = Common::Result<T, std::error_code>;

/**
 * @brief Groups IPC failures for consistent handling without losing the native error.
 */
enum class ErrorKind {
    NONE,               ///< No error was reported.
    UNSUPPORTED,        ///< The platform does not offer this operation.
    INVALID_ADDRESS,    ///< The endpoint name or pathname is invalid.
    ACCESS_DENIED,      ///< The operating system refused access.
    ADDRESS_IN_USE,     ///< Another listener owns the address.
    NOT_READY,          ///< The listener is absent, starting, or busy.
    BUSY,               ///< The asynchronous worker pool cannot admit more requests.
    TIMED_OUT,          ///< The operation reached its deadline.
    DISCONNECTED,       ///< The channel is closed or the peer exited.
    MESSAGE_TOO_LARGE,  ///< The frame exceeds the permitted payload size.
    SYSTEM_ERROR,       ///< The caller should consult the native error.
    CANCELLED,          ///< Local cancellation or shutdown stopped the operation.
};

/**
 * @brief Identifies an error for which another connection attempt may succeed.
 * @param error Error returned by Channel::Connect.
 * @return True for an unpublished, busy or disconnected endpoint.
 * @details This classification applies only before any application message was sent.
 */
[[nodiscard]] inline bool IsRetryableConnectError(const std::error_code& error) noexcept {
    return error == std::errc::no_such_file_or_directory ||
           error == std::errc::connection_refused ||
           error == std::errc::resource_unavailable_try_again ||
           error == std::errc::connection_reset || error == std::errc::connection_aborted ||
           error == std::errc::not_connected;
}

/**
 * @brief Interprets an IPC error independently of platform-specific error numbers.
 * @param error Original error from an IPC operation.
 * @return Portable category. The original error remains available for diagnostics.
 */
[[nodiscard]] inline ErrorKind ClassifyError(const std::error_code& error) noexcept {
    if (!error) {
        return ErrorKind::NONE;
    }
    if (error == std::errc::operation_not_supported || error == std::errc::not_supported ||
        error == std::errc::function_not_supported) {
        return ErrorKind::UNSUPPORTED;
    }
    if (error == std::errc::invalid_argument || error == std::errc::filename_too_long) {
        return ErrorKind::INVALID_ADDRESS;
    }
    if (error == std::errc::permission_denied || error == std::errc::operation_not_permitted ||
        error == std::errc::read_only_file_system) {
        return ErrorKind::ACCESS_DENIED;
    }
    if (error == std::errc::address_in_use) {
        return ErrorKind::ADDRESS_IN_USE;
    }
    if (error == std::errc::device_or_resource_busy) {
        return ErrorKind::BUSY;
    }
    if (error == std::errc::timed_out) {
        return ErrorKind::TIMED_OUT;
    }
    if (error == std::errc::operation_canceled) {
        return ErrorKind::CANCELLED;
    }
    if (error == std::errc::message_size) {
        return ErrorKind::MESSAGE_TOO_LARGE;
    }
    if (error == std::errc::connection_reset || error == std::errc::connection_aborted ||
        error == std::errc::not_connected || error == std::errc::broken_pipe ||
        error == std::errc::bad_file_descriptor) {
        return ErrorKind::DISCONNECTED;
    }
    return IsRetryableConnectError(error) ? ErrorKind::NOT_READY : ErrorKind::SYSTEM_ERROR;
}

/**
 * @brief Provides a plain-language summary suitable for command-line diagnostics.
 * @param error Original error from an IPC operation.
 * @return Static summary in English. Use the category for programmatic decisions.
 */
[[nodiscard]] inline std::string_view DescribeError(const std::error_code& error) noexcept {
    switch (ClassifyError(error)) {
    case ErrorKind::NONE:        return "No IPC error.";
    case ErrorKind::UNSUPPORTED: return "Local IPC is unavailable on this system.";
    case ErrorKind::INVALID_ADDRESS:
        return "Check the endpoint name and use a short absolute runtime path.";
    case ErrorKind::ACCESS_DENIED:
        return "Check that both processes use the same account and a private runtime directory.";
    case ErrorKind::ADDRESS_IN_USE:    return "Another instance is listening at this address.";
    case ErrorKind::NOT_READY:         return "The other process is not ready to accept a connection.";
    case ErrorKind::BUSY:              return "IPC is busy. Try again after a request finishes.";
    case ErrorKind::TIMED_OUT:         return "The IPC operation timed out.";
    case ErrorKind::DISCONNECTED:      return "The connection closed or the other process exited.";
    case ErrorKind::MESSAGE_TOO_LARGE: return "Send less data in each IPC message.";
    case ErrorKind::SYSTEM_ERROR:      return "The operating system returned an IPC error.";
    case ErrorKind::CANCELLED:         return "The IPC operation was cancelled.";
    }
    return "The operating system returned an IPC error.";
}

}  // namespace XOS::Ipc

#endif  // XOS_IPC_RESULT_H
