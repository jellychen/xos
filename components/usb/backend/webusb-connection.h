/**
 * @file webusb-connection.h
 * @brief Bridges the USB component to the browser's WebUSB API.
 */

#ifndef XOS_USB_BACKEND_WEBUSB_CONNECTION_H
#define XOS_USB_BACKEND_WEBUSB_CONNECTION_H

#include "connection.h"

#include <emscripten/val.h>
#include <memory>

namespace XOS::Usb::Detail {

/**
 * @brief Get the browser's currently authorized USB devices.
 * @return Browser USBDevice array or a platform error.
 */
Result<emscripten::val> ListWebDevices();

/**
 * @brief Open a browser-authorized USBDevice.
 * @param device Borrowed JavaScript USBDevice reference.
 * @return Owning WebUSB connection or its open error.
 */
Result<std::unique_ptr<Connection>> OpenWebDevice(const emscripten::val& device);

}  // namespace XOS::Usb::Detail

#endif  // XOS_USB_BACKEND_WEBUSB_CONNECTION_H
