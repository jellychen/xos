/**
 * @file image-asset.cc
 * @brief Loads encoded raster assets into Skia images.
 */

#include "image-asset.h"

#include "include/core/SkData.h"
#include "include/core/SkImage.h"

#include <string>
#include <utility>

namespace XOS::UI::Detail {

/**
 * @brief Retain the encoded file as a deferred Skia image.
 * @param path UTF-8 local file path.
 * @return Image or null when the file is unreadable or unsupported.
 */
sk_sp<SkImage> LoadRasterImage(std::string_view path) {
    auto data = SkData::MakeFromFileName(std::string(path).c_str());
    return data ? SkImages::DeferredFromEncodedData(std::move(data)) : nullptr;
}

}
