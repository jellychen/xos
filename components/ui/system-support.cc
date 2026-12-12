/**
 * @file system-support.cc
 * @brief Reports the user interface capabilities available on the current system.
 */

#include "system-support.h"

#if defined(XOS_UI_HAS_VIDEO)
#include "../av/system-support.h"
#endif

namespace XOS::UI {

/**
 * @brief Report the current system and build's user interface support.
 * @details Desktop windows use AppKit, Win32 or Linux display backends. WebView availability
 * varies.
 * @return The component's system support level.
 */
XOS::SystemSupport IsCurrentSystemSupported() noexcept {
#if defined(XOS_UI_APPKIT) || defined(NXR_UI_WEBVIEW2)
    return SystemSupport::SUPPORTED;
#elif defined(XOS_UI_DESKTOP)
    return SystemSupport::PARTIALLY_SUPPORTED;
#else
    return SystemSupport::UNSUPPORTED;
#endif
}

/**
 * @brief Check video support independently of the window renderer.
 * @return Support for this build without allocating a view or opening a device.
 */
SystemSupport IsVideoViewSupported() noexcept {
#if defined(XOS_UI_HAS_VIDEO)
    return AV::IsCurrentSystemSupported();
#else
    return SystemSupport::UNSUPPORTED;
#endif
}

}  // namespace XOS::UI
