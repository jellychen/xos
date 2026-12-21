/**
 * @file pixel-size.h
 * @brief Framebuffer dimensions in physical pixels.
 */

#ifndef NXR_RENDER_CORE_PIXEL_SIZE_H
#define NXR_RENDER_CORE_PIXEL_SIZE_H

namespace XOS::Nerion {

/**
 * @brief Framebuffer dimensions in physical pixels.
 */
struct PixelSize {
    /**
     * @brief Horizontal pixel count.
     */
    int width_{};

    /**
     * @brief Vertical pixel count.
     */
    int height_{};

    /**
     * @brief Compare the width and height.
     */
    constexpr bool operator==(const PixelSize&) const = default;
};

namespace Detail {

/**
 * @brief CPU-side framebuffer limit, with native backend limits checked at allocation.
 */
inline constexpr int maxFramebufferExtent = 16384;

}  // namespace Detail
}  // namespace XOS::Nerion
#endif
