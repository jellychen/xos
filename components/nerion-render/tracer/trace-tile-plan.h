/**
 * @file trace-tile-plan.h
 * @brief Stable tile indexing for native and cooperative trace schedulers.
 */

#ifndef NXR_RENDER_TRACER_TRACE_TILE_PLAN_H
#define NXR_RENDER_TRACER_TRACE_TILE_PLAN_H

#include "../core/pixel-size.h"

#include <algorithm>
#include <cstddef>
#include <utility>

namespace XOS::Nerion::Detail {

/**
 * @brief Map each logical tile to its first pixel and cropped shape.
 */
class TraceTilePlan final {
public:

    /**
     * @brief Resolve a tile grid for a validated frame.
     * @param frame Output dimensions in pixels.
     * @param configured Explicit tile shape, or zero for automatic linear batches.
     * @param linearLimit Maximum automatic batch size.
     */
    TraceTilePlan(PixelSize frame, PixelSize configured, std::size_t linearLimit) noexcept
        : frame_(frame),
          tile_{
              std::min(configured.width_, frame.width_),
              std::min(configured.height_, frame.height_)},
          linear_limit_(linearLimit),
          pixels_(static_cast<std::size_t>(frame.width_) * frame.height_) {
        if (tile_.width_ > 0) {
            columns_ = (frame_.width_ + tile_.width_ - 1) / tile_.width_;
            count_   = columns_ * ((frame_.height_ + tile_.height_ - 1) / tile_.height_);
        } else {
            count_ = (pixels_ + linear_limit_ - 1) / linear_limit_;
        }
    }

    /**
     * @brief Count tiles in the frame.
     * @return Number of addressable tiles.
     */
    [[nodiscard]] std::size_t Count() const noexcept {
        return count_;
    }

    /**
     * @brief Return the tile row stride, or zero for flat batches.
     */
    [[nodiscard]] std::size_t Columns() const noexcept {
        return columns_;
    }

    /**
     * @brief Resolve the tile's row-major origin and extent.
     * @param index Valid tile index.
     * @return Pixel offset and actual tile dimensions.
     */
    [[nodiscard]] std::pair<std::size_t, PixelSize> At(std::size_t index) const noexcept {
        if (count_ == pixels_) {
            return {
                index, {1, 1}
            };
        }
        if (columns_ == 0) {
            const auto first = index * linear_limit_;
            return {
                first, {static_cast<int>(std::min(linear_limit_, pixels_ - first)), 1}
            };
        }
        const auto x = static_cast<int>(index % columns_) * tile_.width_;
        const auto y = static_cast<int>(index / columns_) * tile_.height_;
        return {
            static_cast<std::size_t>(y) * frame_.width_ + x,
            {std::min(tile_.width_, frame_.width_ - x),
                                                  std::min(tile_.height_, frame_.height_ - y)}
        };
    }

private:

    /**
     * @brief Frame layout and explicit tile shape.
     */
    PixelSize frame_, tile_;

    /**
     * @brief Automatic tile size, frame area and logical grid dimensions.
     */
    std::size_t linear_limit_, pixels_, columns_{}, count_{};
};

}  // namespace XOS::Nerion::Detail

#endif  // NXR_RENDER_TRACER_TRACE_TILE_PLAN_H
