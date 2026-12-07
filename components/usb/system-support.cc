/**
 * @file system-support.cc
 * @brief Reports the current build's USB host support.
 */

#include "system-support.h"

#include "context.h"

namespace XOS::Usb {

/**
 * @brief Classify host USB support independently of the connected hardware.
 * @return Build-level USB support classification.
 */
SystemSupport IsCurrentSystemSupported() noexcept {
    if (!Context::HasBackend()) {
        return SystemSupport::UNSUPPORTED;
    }
#if defined(__ANDROID__) || defined(__OHOS__) || defined(__EMSCRIPTEN__) || defined(_WIN32)
    return SystemSupport::PARTIALLY_SUPPORTED;
#else
    return SystemSupport::SUPPORTED;
#endif
}

}  // namespace XOS::Usb
