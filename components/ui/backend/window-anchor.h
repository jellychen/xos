#pragma once

#include "include/core/SkRect.h"
#include <algorithm>

namespace XOS::UI {

// Row-major positions relative to the usable monitor area, in desktop coordinates.
enum class WindowAnchor {
    TOP_LEFT, TOP, TOP_RIGHT,
    LEFT, CENTER, RIGHT,
    BOTTOM_LEFT, BOTTOM, BOTTOM_RIGHT
};

namespace Detail {
inline SkIRect AnchorFrame(WindowAnchor anchor, SkIRect work, int width, int height) {
    const auto index = static_cast<unsigned>(anchor);
    if (index > 8 || work.isEmpty() || width <= 0 || height <= 0) return SkIRect::MakeEmpty();
    width = std::min(width, work.width());
    height = std::min(height, work.height());
    const auto offset = [](int space, unsigned alignment) {
        return alignment == 0 ? 0 : alignment == 1 ? space / 2 : space;
    };
    return SkIRect::MakeXYWH(work.left() + offset(work.width() - width, index % 3),
                             work.top() + offset(work.height() - height, index / 3), width, height);
}
}
}
