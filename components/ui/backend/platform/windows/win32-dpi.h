/**
 * @file win32-dpi.h
 * @brief Resolve a Win32 client extent without mixing two DPI generations.
 */

#ifndef XOS_UI_BACKEND_PLATFORM_WINDOWS_WIN32_DPI_H
#define XOS_UI_BACKEND_PLATFORM_WINDOWS_WIN32_DPI_H

#include "../../window-metrics.h"

namespace XOS::UI::Detail {

/**
 * @brief The notification owns the proposed geometry during synchronous SetWindowPos.
 * A failed DPI query must not turn a valid scaled window back into a 96 DPI one.
 * @param current Current item identity, if available.
 * @param width Horizontal extent in the target coordinate space.
 * @param height Vertical extent in the target coordinate space.
 * @param windowDpi Window dpi.
 * @param notifiedDpi Notified dpi.
 * @return Current client dimensions and display scale.
 */
inline WindowMetrics Win32ClientMetrics(
    WindowMetrics current,
    int           width,
    int           height,
    unsigned      windowDpi,
    unsigned      notifiedDpi = 0) noexcept {
    current.pixel_width_  = width;
    current.pixel_height_ = height;
    if (const unsigned dpi = notifiedDpi ? notifiedDpi : windowDpi) {
        current.scale_ = dpi / 96.f;
    }
    return current;
}

}

#endif  // XOS_UI_BACKEND_PLATFORM_WINDOWS_WIN32_DPI_H
