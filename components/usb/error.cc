/**
 * @file error.cc
 * @brief Formats portable USB diagnostics and translates backend error codes.
 */

#include "error.h"

#if defined(XOS_USB_HAS_LIBUSB)
#include "backend-error.h"
#include "native.h"
#endif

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
        case ErrorCode::ACCESS_DENIED: return "USB access denied by the operating system";
        case ErrorCode::DISCONNECTED: return "USB device disconnected or handle closed";
        case ErrorCode::NOT_FOUND: return "USB device or resource not found";
        case ErrorCode::BUSY: return "USB resource is in use by another caller or driver";
        case ErrorCode::TIMED_OUT: return "USB operation timed out";
        case ErrorCode::BUFFER_OVERFLOW: return "USB data exceeded the transfer buffer";
        case ErrorCode::STALL: return "USB endpoint stalled or rejected the request";
        case ErrorCode::INTERRUPTED: return "USB operation interrupted";
        case ErrorCode::OUT_OF_MEMORY: return "USB backend ran out of memory";
        case ErrorCode::UNSUPPORTED: return "USB operation unsupported by this backend or platform";
        case ErrorCode::IO: return "USB input/output error";
        default: return "Unexpected USB backend error";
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
        message += " (libusb ";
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

#if defined(XOS_USB_HAS_LIBUSB)
namespace Detail {

namespace {

/**
 * @brief Match the upstream error code to a portable reason.
 * @param code Negative libusb error code.
 * @return Portable counterpart, or OTHER for unfamiliar backend codes.
 */
ErrorCode TranslateError(int code) noexcept {
    switch (code) {
        case LIBUSB_ERROR_IO: return ErrorCode::IO;
        case LIBUSB_ERROR_INVALID_PARAM: return ErrorCode::INVALID_ARGUMENT;
        case LIBUSB_ERROR_ACCESS: return ErrorCode::ACCESS_DENIED;
        case LIBUSB_ERROR_NO_DEVICE: return ErrorCode::DISCONNECTED;
        case LIBUSB_ERROR_NOT_FOUND: return ErrorCode::NOT_FOUND;
        case LIBUSB_ERROR_BUSY: return ErrorCode::BUSY;
        case LIBUSB_ERROR_TIMEOUT: return ErrorCode::TIMED_OUT;
        case LIBUSB_ERROR_OVERFLOW: return ErrorCode::BUFFER_OVERFLOW;
        case LIBUSB_ERROR_PIPE: return ErrorCode::STALL;
        case LIBUSB_ERROR_INTERRUPTED: return ErrorCode::INTERRUPTED;
        case LIBUSB_ERROR_NO_MEM: return ErrorCode::OUT_OF_MEMORY;
        case LIBUSB_ERROR_NOT_SUPPORTED: return ErrorCode::UNSUPPORTED;
        default: return ErrorCode::OTHER;
    }
}

}  // namespace

/**
 * @brief Preserve native diagnostics and any partial transfer progress.
 * @param code Negative libusb error code.
 * @param operation Operation name backed by static storage.
 * @param transferred Bytes already transferred.
 * @return Portable USB error with backend detail.
 */
Error MakeBackendError(int code, const char* operation, std::size_t transferred) noexcept {
    return {TranslateError(code), operation, code, transferred};
}

/**
 * @brief Convert a libusb status with no payload.
 * @param code Zero for success or a negative error code.
 * @param operation Operation name backed by static storage.
 * @return Success or the converted native error.
 */
Result<void> MakeStatus(int code, const char* operation) noexcept {
    if (code < 0) {
        return Result<void>::Failure(MakeBackendError(code, operation));
    }
    return Result<void>::Success();
}

}  // namespace Detail
#endif

}  // namespace XOS::Usb
