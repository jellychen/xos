/**
 * @file pixel-rect.h
 * @brief Integer top-left rectangle in physical pixels, normally relative to its render target.
 */

#ifndef NXR_RENDER_ADAPTER_PIXEL_RECT_H
#define NXR_RENDER_ADAPTER_PIXEL_RECT_H

#include "../core/pixel-size.h"

namespace XOS::Nerion::Detail {

/**
 * @brief Integer top-left rectangle in physical pixels, normally relative to its render target.
 */
struct PixelRect {
    /**
     * @brief Left edge.
     */
    int x_;

    /**
     * @brief Top edge.
     */
    int y_;

    /**
     * @brief Horizontal extent.
     */
    int width_;

    /**
     * @brief Vertical extent.
     */
    int height_;

    /**
     * @brief Return the extent for texture allocation.
     */
    [[nodiscard]] PixelSize Size() const noexcept {
        return {width_, height_};
    }

    /**
     * @brief Compare origin and extent for compatible pass batching.
     */
    bool operator==(const PixelRect&) const = default;
};

}  // namespace XOS::Nerion::Detail
#endif
