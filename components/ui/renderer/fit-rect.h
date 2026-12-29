/**
 * @file fit-rect.h
 * @brief Fits a drawable into a logical layout rectangle.
 */

#ifndef NXR_UI_RENDERER_FIT_RECT_H
#define NXR_UI_RENDERER_FIT_RECT_H

#include "include/core/SkRect.h"
#include "include/core/SkSize.h"

#include <algorithm>

namespace XOS::UI::Detail {

/**
 * @brief Center a drawable without changing its aspect ratio.
 * @param source Natural width and height.
 * @param bounds Available logical area.
 * @param cover True to fill the area by allowing centered overflow.
 * @return Centered rectangle, or empty when either dimension is unavailable.
 */
[[nodiscard]] inline SkRect FitRect(SkSize source, const SkRect& bounds, bool cover = false) {
    if (source.isEmpty() || bounds.isEmpty()) {
        return SkRect::MakeEmpty();
    }
    const auto horizontal = bounds.width() / source.width();
    const auto vertical   = bounds.height() / source.height();
    const auto scale      = cover ? std::max(horizontal, vertical) : std::min(horizontal, vertical);
    const auto width      = source.width() * scale;
    const auto height     = source.height() * scale;
    return SkRect::MakeXYWH(
        bounds.centerX() - width / 2, bounds.centerY() - height / 2, width, height);
}

}

#endif
