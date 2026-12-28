/**
 * @file win32-dpi.h
 * @brief Resolve a Win32 client extent without mixing two DPI generations.
 */
#pragma once

#include "../../window-metrics.h"

namespace XOS::UI::Detail {

// The notification owns the proposed geometry during synchronous SetWindowPos.
// A failed DPI query must not turn a valid scaled window back into a 96 DPI one.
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
