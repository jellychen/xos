/**
 * @file system-support.cc
 * @brief Reports the capture capabilities available on the current system.
 */

#include "system-support.h"

#if defined(XOS_CAPTURE_DESKTOP)
#include "platform/ffmpeg-device.h"
#endif

namespace XOS::Capture {

/**
 * @brief Report the current system and build's capture support.
 * @details Mobile capture and Unix desktops without both display backends expose a subset.
 * @return The component's system support level.
 */
XOS::SystemSupport IsCurrentSystemSupported() noexcept {
#if defined(XOS_CAPTURE_MACOS)
    return SystemSupport::SUPPORTED;
#elif defined(XOS_CAPTURE_DESKTOP) && defined(_WIN32) && !defined(__CYGWIN__)
    return Detail::HasDeviceInput("dshow") ? SystemSupport::SUPPORTED : SystemSupport::PARTIALLY_SUPPORTED;
#elif defined(NXR_CAPTURE_HAS_WAYLAND) && defined(NXR_CAPTURE_HAS_X11)
    return Detail::HasDeviceInput("v4l2") ? SystemSupport::SUPPORTED : SystemSupport::PARTIALLY_SUPPORTED;
#elif defined(XOS_CAPTURE_NATIVE) || defined(NXR_CAPTURE_HAS_WAYLAND) || defined(NXR_CAPTURE_HAS_X11)
    return SystemSupport::PARTIALLY_SUPPORTED;
#elif defined(XOS_CAPTURE_DESKTOP)
    // An FFmpeg SDK may contain libavdevice with every relevant input disabled.
    const bool camera = Detail::HasDeviceInput("v4l2");
#if defined(__linux__)
    const bool audio = Detail::HasDeviceInput("alsa");
#else
    const bool audio = Detail::HasDeviceInput("sndio") || Detail::HasDeviceInput("oss");
#endif
    return camera || audio || Detail::HasDeviceInput("x11grab")
        ? SystemSupport::PARTIALLY_SUPPORTED : SystemSupport::UNSUPPORTED;
#else
    return SystemSupport::UNSUPPORTED;
#endif
}

}  // namespace XOS::Capture
