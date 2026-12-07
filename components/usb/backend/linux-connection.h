/**
 * @file linux-connection.h
 * @brief Connects discovery to the Linux usbfs transport.
 */

#ifndef XOS_USB_BACKEND_LINUX_CONNECTION_H
#define XOS_USB_BACKEND_LINUX_CONNECTION_H

#include "connection.h"

#include <memory>

namespace XOS::Usb::Detail {

/**
 * @brief Translate errno returned by a Linux USB operation.
 * @param code Captured errno.
 * @param operation USB operation name.
 * @return Native detail and portable USB error classification.
 */
Error LinuxError(int code, const char* operation) noexcept;

/**
 * @brief Take ownership of a USB device descriptor.
 * @param fd Open usbfs device descriptor, transferred even if allocation fails.
 * @return New owning USB connection.
 * @throws std::bad_alloc If connection state cannot be allocated.
 */
std::unique_ptr<Connection> AdoptLinuxDescriptor(int fd);

}  // namespace XOS::Usb::Detail

#endif  // XOS_USB_BACKEND_LINUX_CONNECTION_H
