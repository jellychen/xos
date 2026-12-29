/**
 * @file tile-damage.h
 * @brief Tracks a bounded set of non-overlapping dirty rectangles within one tile.
 */

#ifndef NXR_UI_RENDERER_TILE_TILE_DAMAGE_H
#define NXR_UI_RENDERER_TILE_TILE_DAMAGE_H

#include "include/core/SkRect.h"

#include <array>
#include <cstddef>
#include <span>

namespace XOS::UI::Detail {

/**
 * @brief Accumulates physical tile damage without allocating during invalidation.
 */
struct TileDamage {
    /**
     * @brief Join intersecting rectangles and collapse to one bound if the set fills up.
     * @param rect Nonempty physical rectangle already clipped to the tile.
     */
    void Add(SkIRect rect) noexcept {
        std::size_t index = 0;
        while (index < count_) {
            if (SkIRect::Intersects(rect, rectangles_[index])) {
                rect.join(rectangles_[index]);
                rectangles_[index] = rectangles_[--count_];

                /*
                 * The enlarged rectangle can now overlap one already visited.
                 */
                index = 0;
            } else {
                ++index;
            }
        }
        if (count_ == rectangles_.size()) {
            for (const auto& rectangle : GetRectangles()) {
                rect.join(rectangle);
            }
            count_ = 0;
        }
        rectangles_[count_++] = rect;
    }

    /**
     * @brief Borrow the current non-overlapping coverage.
     * @return Physical rectangles valid until the next update.
     */
    [[nodiscard]] std::span<const SkIRect> GetRectangles() const noexcept {
        return std::span(rectangles_).first(count_);
    }

    /**
     * @brief Forget the consumed damage while retaining the inline slots.
     */
    void Clear() noexcept {
        count_ = 0;
    }

private:

    /**
     * @brief Physical rectangles clipped to the same tile.
     */
    std::array<SkIRect, 4> rectangles_{};

    /**
     * @brief Number of initialized rectangle slots.
     */
    std::size_t count_ = 0;
};

}

#endif
