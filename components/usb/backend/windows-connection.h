/**
 * @file windows-connection.h
 * @brief Opens native WinUSB files and retrieves their device descriptors.
 */

#ifndef XOS_USB_BACKEND_WINDOWS_CONNECTION_H
#define XOS_USB_BACKEND_WINDOWS_CONNECTION_H

#include "connection.h"

#include <memory>
#include <windows.h>
#include <winusb.h>

namespace XOS::Usb::Detail {

/**
 * @brief Map a Win32 USB error to the portable error channel.
 * @param code Captured GetLastError value.
 * @param operation Operation name for diagnostics.
 * @return Native error detail and portable classification.
 */
Error WindowsError(DWORD code, const char* operation) noexcept;

/**
 * @brief Transfer ownership of a WinUSB-compatible file into a connection.
 * @param file Open file handle, closed if the USB interface cannot be initialized.
 * @return Owning connection or an error.
 */
Result<std::unique_ptr<Connection>> AdoptWinUsbFile(HANDLE file);

}  // namespace XOS::Usb::Detail

#endif  // XOS_USB_BACKEND_WINDOWS_CONNECTION_H
