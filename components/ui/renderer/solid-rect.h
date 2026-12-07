/**
 * @file solid-rect.h
 * @brief Describes opaque UI rectangles that can share one GPU draw.
 */

#ifndef NXR_UI_RENDERER_SOLID_RECT_H
#define NXR_UI_RENDERER_SOLID_RECT_H

#include "include/core/SkColor.h"
#include "include/core/SkRect.h"

#include <cstddef>
#include <span>

class SkCanvas;

namespace XOS::UI::Detail {

/**
 * @brief One opaque, unadorned rectangle in the canvas's local coordinate space.
 */
struct SolidRect {
    /**
     * @brief Local edges of the rectangle.
     */
    SkRect bounds_;

    /**
     * @brief Opaque sRGB fill.
     */
    SkColor color_;
};

/**
 * @brief Maximum rectangles in one 16-bit indexed draw.
 */
inline constexpr std::size_t kSolidRectBatchLimit = 1024;

/**
 * @brief Draw a consecutive run of rectangles in their original stacking order.
 * @param canvas Borrowed Ganesh canvas with a rectangular clip and scale/translate transform.
 * @param rects Opaque fills to draw, up to kSolidRectBatchLimit per call.
 */
void DrawSolidRects(SkCanvas& canvas, std::span<const SolidRect> rects);

}

#endif
