/**
 * @file native.h
 * @brief Exposes the complete upstream C API on builds linked with libusb.
 */

#ifndef XOS_USB_NATIVE_H
#define XOS_USB_NATIVE_H

#if !defined(XOS_USB_HAS_LIBUSB)
#error "This USB target has no libusb backend. Include usb.h for the portable C++ API."
#endif

#include <libusb.h>

#endif  // XOS_USB_NATIVE_H
