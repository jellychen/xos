/**
 * @file error.cc
 * @brief Formats portable USB diagnostics and translates backend error codes.
 */

#include "error.h"

namespace XOS::Usb {

namespace {

/**
 * @brief Get the diagnostic associated with a portable error.
 * @param code Portable USB error.
 * @return Human-readable reason with static storage duration.
 */
const char* DescribeError(ErrorCode code) noexcept {
    switch (code) {
    case ErrorCode::INVALID_ARGUMENT: return "Invalid USB request or buffer";
    case ErrorCode::ACCESS_DENIED:    return "USB access denied by the operating system";
    case ErrorCode::DISCONNECTED:     return "USB device disconnected or handle closed";
    case ErrorCode::NOT_FOUND:        return "USB device or resource not found";
    case ErrorCode::BUSY:             return "USB resource is in use by another caller or driver";
    case ErrorCode::TIMED_OUT:        return "USB operation timed out";
    case ErrorCode::BUFFER_OVERFLOW:  return "USB data exceeded the transfer buffer";
    case ErrorCode::STALL:            return "USB endpoint stalled or rejected the request";
    case ErrorCode::INTERRUPTED:      return "USB operation interrupted";
    case ErrorCode::OUT_OF_MEMORY:    return "USB backend ran out of memory";
    case ErrorCode::UNSUPPORTED:      return "USB operation unsupported by this backend or platform";
    case ErrorCode::IO:               return "USB input/output error";
    default:                          return "Unexpected USB backend error";
    }
}

}  // namespace

/**
 * @brief Build a diagnostic from the operation, portable reason, and available transfer details.
 * @return Human-readable USB error.
 * @throws std::bad_alloc If the diagnostic cannot be allocated.
 */
std::string Error::GetDiagnostic() const {
    std::string message(operation_);
    message += ": ";
    message += DescribeError(code_);
    if (native_code_ != 0) {
        message += " (native ";
        message += std::to_string(native_code_);
        message += ')';
    }
    if (transferred_ != 0) {
        message += " after transferring ";
        message += std::to_string(transferred_);
        message += " bytes";
    }
    return message;
}

}  // namespace XOS::Usb
