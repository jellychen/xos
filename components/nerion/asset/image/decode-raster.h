/**
 * @file decode-raster.h
 * @brief Limit source dimensions before decoding local PNG and JPEG inputs.
 */
#ifndef NXR_ASSET_IMAGE_DECODE_RASTER_H
#define NXR_ASSET_IMAGE_DECODE_RASTER_H

#include "../../core/pixel-size.h"
#include <filesystem>
#include <memory>

namespace XOS::Nerion {
class Texture;

namespace Detail {

/**
 * @brief Validate the encoded dimensions before allocating a raster texture.
 * @param path Local PNG or JPEG image.
 * @param limit Maximum accepted width and height in pixels.
 * @return Top-down sRGB pixels with straight alpha.
 * @throws std::exception If the source exceeds the bounds or cannot be decoded.
 */
[[nodiscard]] std::shared_ptr<const Texture> DecodeRasterImage(
    const std::filesystem::path& path,
    PixelSize                    limit);
}
}
#endif
