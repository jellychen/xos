/**
 * @file canvas-2d.cc
 * @brief Records retained Canvas2D drawing commands.
 */

#include "canvas-2d.h"

#include <stdexcept>

namespace XOS::Nerion {

/**
 * @brief Append a filled rectangle in top-left logical coordinates.
 * @param bounds Rectangle in logical pixels relative to the canvas.
 * @param color Linear RGBA color with straight alpha.
 */
void Canvas2D::FillRect(Rect bounds, Color color) {
    if (!bounds.IsValid()) {
        throw std::invalid_argument("Canvas rectangle must be finite with nonnegative dimensions");
    }
    if (bounds.width_ > 0 && bounds.height_ > 0 && color.a_ > 0) {
        rectangles_.push_back({bounds, color});
    }
}

}  // namespace XOS::Nerion
