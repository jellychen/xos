/**
 * @file backend-error.h
 * @brief Converts backend and validation failures to portable USB results.
 */

#ifndef XOS_USB_BACKEND_ERROR_H
#define XOS_USB_BACKEND_ERROR_H

#include "error.h"

namespace XOS::Usb::Detail {

/**
 * @brief Convert a negative libusb return code to a portable error.
 * @param code Negative libusb result code.
 * @param operation Operation name backed by static storage.
 * @param transferred Bytes the backend transferred before failing.
 * @return The portable reason together with the original diagnostics.
 */
[[nodiscard]] Error MakeBackendError(
    int code,
    const char* operation,
    std::size_t transferred = 0) noexcept;

/**
 * @brief Propagate a libusb call whose success carries no payload.
 * @param code Zero for success or a negative libusb error.
 * @param operation Operation name backed by static storage.
 * @return Success or the converted native error.
 */
[[nodiscard]] Result<void> MakeStatus(int code, const char* operation) noexcept;

}  // namespace XOS::Usb::Detail

#endif  // XOS_USB_BACKEND_ERROR_H
