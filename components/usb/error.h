/**
 * @file error.h
 * @brief Describes USB failures and the progress made before a transfer failed.
 */

#ifndef XOS_USB_ERROR_H
#define XOS_USB_ERROR_H

#include "common/types/result.h"

#include <cstddef>
#include <string>

namespace XOS::Usb {

/**
 * @brief Portable reasons for USB operation failures.
 */
enum class ErrorCode {
    /**
     * @brief The request or buffer is invalid.
     */
    INVALID_ARGUMENT,
    /**
     * @brief The OS denied access to the device.
     */
    ACCESS_DENIED,
    /**
     * @brief The device disconnected or is no longer available.
     */
    DISCONNECTED,
    /**
     * @brief The requested device, descriptor, or resource was not found.
     */
    NOT_FOUND,
    /**
     * @brief Another driver or caller holds the requested resource.
     */
    BUSY,
    /**
     * @brief The transfer exceeded its timeout.
     */
    TIMED_OUT,
    /**
     * @brief The device returned more data than the buffer could hold.
     */
    BUFFER_OVERFLOW,
    /**
     * @brief The endpoint stalled or rejected the request.
     */
    STALL,
    /**
     * @brief The OS interrupted the operation.
     */
    INTERRUPTED,
    /**
     * @brief The backend could not allocate resources.
     */
    OUT_OF_MEMORY,
    /**
     * @brief The current platform or backend lacks this operation.
     */
    UNSUPPORTED,
    /**
     * @brief The device or backend reported an I/O failure.
     */
    IO,
    /**
     * @brief The backend reported another error.
     */
    OTHER,
};

/**
 * @brief An operation failure with optional native diagnostics and transfer progress.
 */
struct Error {
    /**
     * @brief Portable reason for this failure.
     */
    ErrorCode code_;

    /**
     * @brief Name of the failed operation, backed by a string literal.
     */
    const char* operation_;

    /**
     * @brief Raw operating-system error, or zero when the wrapper generated the error.
     */
    int native_code_ = 0;

    /**
     * @brief Bytes already transferred when the backend reports partial progress.
     */
    std::size_t transferred_ = 0;

    /**
     * @brief Format this error for a caller or log.
     * @return The operation name, error reason, and any reported transfer progress.
     * @throws std::bad_alloc If the diagnostic string cannot be allocated.
     */
    [[nodiscard]] std::string GetDiagnostic() const;
};

/**
 * @brief A USB operation result with a typed error.
 * @tparam T Value type, or void for operations without a payload.
 */
template <class T>
using Result = Common::Result<T, Error>;

}  // namespace XOS::Usb

#endif  // XOS_USB_ERROR_H
