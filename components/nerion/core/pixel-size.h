/**
 * @file pixel-size.h
 * @brief Framebuffer dimensions in physical pixels.
 */

#ifndef NXR_CORE_PIXEL_SIZE_H
#define NXR_CORE_PIXEL_SIZE_H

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

}  // namespace XOS::Nerion
#endif
