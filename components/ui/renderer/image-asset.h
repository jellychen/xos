/**
 * @file image-asset.h
 * @brief Opens local raster assets for Skia-backed views.
 */

#ifndef NXR_UI_RENDERER_IMAGE_ASSET_H
#define NXR_UI_RENDERER_IMAGE_ASSET_H

#include "include/core/SkRefCnt.h"

#include <string_view>

class SkImage;

namespace XOS::UI::Detail {

/**
 * @brief Open a raster image, deferring pixel decoding until needed.
 * @param path UTF-8 local file path.
 * @return Shared asset, or null for an unreadable or unrecognized file.
 */
[[nodiscard]] sk_sp<SkImage> LoadRasterImage(std::string_view path);

}

#endif
