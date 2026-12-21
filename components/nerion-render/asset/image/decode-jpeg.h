/**
 * @file decode-jpeg.h
 * @brief Borrows the existing raster decoder for the two images in an Ultra HDR container.
 */

#ifndef NXR_RENDER_ASSET_IMAGE_DECODE_JPEG_H
#define NXR_RENDER_ASSET_IMAGE_DECODE_JPEG_H

#include "../../core/pixel-size.h"

#include <cstdint>
#include <memory>
#include <span>

namespace XOS::Nerion::Detail {

/**
 * @brief A JPEG decoded into top-down RGB8 without applying an ICC transform.
 */
struct JpegPixels {
    /**
     * @brief Decoded width and height in pixels.
     */
    PixelSize size_;

    /**
     * @brief Three bytes per pixel, freed by the original raster decoder.
     */
    std::unique_ptr<std::uint8_t, void (*)(void*)> pixels_;
};

/**
 * @brief Decode a primary or auxiliary JPEG directly from its container span.
 * @param jpeg Complete JPEG byte span.
 * @return Owned RGB8 pixels with no additional staging copy.
 */
[[nodiscard]] JpegPixels DecodeJpegRgb(std::span<const std::uint8_t> jpeg);

}  // namespace XOS::Nerion::Detail
#endif
