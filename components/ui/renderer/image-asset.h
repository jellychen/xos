/**
 * @file image-asset.h
 * @brief Opens local raster assets for Skia-backed views.
 */

#ifndef NXR_UI_RENDERER_IMAGE_ASSET_H
#define NXR_UI_RENDERER_IMAGE_ASSET_H

#include "include/core/SkRefCnt.h"

#include <cstdint>
#include <string_view>

class SkImage;
struct SkISize;

namespace XOS::UI::Detail {

/**
 * @brief Open a raster image, deferring pixel decoding until needed.
 * @param path UTF-8 local file path.
 * @return Shared asset, or null for an unreadable or unrecognized file.
 */
[[nodiscard]] sk_sp<SkImage> LoadRasterImage(std::string_view path);

/**
 * @brief Decode a bounded thumbnail from encoded memory, suitable for a worker thread.
 * @param bytes Encoded image data borrowed only for this call.
 * @param maxPixels Positive upper bound on decoded source pixels.
 * @param dimensions Optional original size after orientation, set only after decoding.
 * @return A raster up to 576 pixels per side, or null for incomplete or oversized images.
 */
[[nodiscard]] sk_sp<SkImage>
DecodeThumbnail(std::string_view bytes, std::int64_t maxPixels, SkISize* dimensions = nullptr);

/**
 * @brief Decode and scale a raster preview to a caller-specified pixel bound.
 * @param bytes Encoded bytes borrowed only during this call.
 * @param maxPixels Maximum decoded source pixels.
 * @param edge Maximum length of either output side in physical pixels.
 * @param dimensions Optional original dimensions after orientation on success.
 * @return An owned raster or null for invalid, incomplete or oversized input.
 */
[[nodiscard]] sk_sp<SkImage> DecodePreview(std::string_view bytes, std::int64_t maxPixels, int edge, SkISize* dimensions);

}

#endif
