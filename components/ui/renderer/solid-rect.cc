/**
 * @file solid-rect.cc
 * @brief Encodes opaque rectangle runs into Skia triangle draws.
 */

#include "solid-rect.h"

#include "include/core/SkCanvas.h"
#include "include/core/SkPaint.h"
#include "include/core/SkVertices.h"

#include <algorithm>
#include <cstdint>

namespace XOS::UI::Detail {

/**
 * @brief Draw more than a few fills as indexed quads, preserving their input order.
 * @param canvas Borrowed Ganesh canvas with the shared transform and clip.
 * @param rects Valid opaque rectangle run.
 */
void DrawSolidRects(SkCanvas& canvas, std::span<const SolidRect> rects) {
    constexpr std::size_t kMinimumBatch = 8;
    SkPaint               paint;
    if (rects.size() < kMinimumBatch) {
        for (const auto& rect : rects) {
            paint.setColor(rect.color_);
            canvas.drawRect(rect.bounds_, paint);
        }
        return;
    }

    const auto          count = static_cast<int>(rects.size());
    SkVertices::Builder vertices(
        SkVertices::kTriangles_VertexMode,
        count * 4,
        count * 6,
        SkVertices::kHasColors_BuilderFlag);
    auto*         positions = vertices.positions();
    auto*         colors    = vertices.colors();
    auto*         indices   = vertices.indices();
    std::uint16_t first     = 0;
    for (const auto& [bounds, color] : rects) {
        bounds.copyToQuad({positions, 4});
        std::fill_n(colors, 4, color);
        indices[0] = first;
        indices[1] = first + 1;
        indices[2] = first + 2;
        indices[3] = first;
        indices[4] = first + 2;
        indices[5] = first + 3;
        positions += 4;
        colors += 4;
        indices += 6;
        first += 4;
    }
    canvas.drawVertices(vertices.detach(), SkBlendMode::kDst, paint);
}

}
