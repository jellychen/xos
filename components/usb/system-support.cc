/**
 * @file system-support.cc
 * @brief Reports build-level USB support without opening a context.
 */

#include "system-support.h"

namespace XOS::Usb {

/**
 * @brief Classify platform access before attempting device discovery or opening a device.
 * @return The level of host support provided by this build.
 */
SystemSupport IsCurrentSystemSupported() noexcept {
#if !defined(XOS_USB_HAS_LIBUSB)
    return SystemSupport::UNSUPPORTED;
#elif defined(__ANDROID__) || defined(__EMSCRIPTEN__) || defined(__OHOS__) || \
    defined(__FreeBSD__) || defined(__OpenBSD__) || defined(__NetBSD__) || defined(__DragonFly__) || \
    defined(__HAIKU__) || defined(__sun)
    return SystemSupport::PARTIALLY_SUPPORTED;
#else
    return SystemSupport::SUPPORTED;
#endif
}

}  // namespace XOS::Usb
