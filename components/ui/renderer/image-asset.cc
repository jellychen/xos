/**
 * @file image-asset.cc
 * @brief Loads encoded raster assets into Skia images.
 */

#include "image-asset.h"

#include "../assets/skia.h"

#include "include/codec/SkCodec.h"
#include "include/core/SkData.h"
#include "include/core/SkImage.h"
#include "include/core/SkSamplingOptions.h"

#include <algorithm>
#include <string>
#include <utility>

namespace XOS::UI::Detail {

/**
 * @brief Retain the encoded file as a deferred Skia image.
 * @param path UTF-8 local file path.
 * @return Image or null when the file is unreadable or unsupported.
 */
sk_sp<SkImage> LoadRasterImage(std::string_view path) {
    auto data = Assets::LoadData(path);
    return data ? SkImages::DeferredFromEncodedData(std::move(data)) : nullptr;
}

/**
 * @brief Decode a bounded thumbnail from encoded memory, suitable for a worker thread.
 * @param bytes Encoded image data borrowed only for this call.
 * @param maxPixels Positive upper bound on decoded source pixels.
 * @param dimensions Optional original size after orientation, set only after decoding.
 * @return A raster up to 576 pixels per side, or null for incomplete or oversized images.
 */
sk_sp<SkImage>
DecodeThumbnail(std::string_view bytes, std::int64_t maxPixels, SkISize* dimensions) {
    return DecodePreview(bytes, maxPixels, 576, dimensions);
}

/**
 * @brief Decode and scale a raster preview to a caller-specified pixel bound.
 * @param bytes Encoded bytes borrowed only during this call.
 * @param maxPixels Maximum decoded source pixels.
 * @param edge Maximum length of either output side in physical pixels.
 * @param dimensions Optional original dimensions after orientation on success.
 * @return An owned raster or null for invalid, incomplete or oversized input.
 */
sk_sp<SkImage>
DecodePreview(std::string_view bytes, std::int64_t maxPixels, int edge, SkISize* dimensions) {
    if (bytes.empty() || maxPixels <= 0 || edge <= 0) {
        return {};
    }
    auto codec = SkCodec::MakeFromData(SkData::MakeWithoutCopy(bytes.data(), bytes.size()));
    if (!codec) {
        return {};
    }
    const auto info   = codec->getInfo();
    const auto pixels = static_cast<std::int64_t>(info.width()) * info.height();
    if (pixels < 1 || pixels > maxPixels) {
        return {};
    }
    const auto diameter  = std::max(info.width(), info.height());
    const auto size      = diameter > edge
                               ? codec->getScaledDimensions(static_cast<float>(edge) / diameter)
                               : info.dimensions();
    auto [image, status] = codec->getImage(info.makeDimensions(size));
    if (!image || status != SkCodec::kSuccess) {
        return {};
    }
    const auto longest = std::max(image->width(), image->height());
    if (longest > edge) {
        const auto scale = [longest, edge](int side) {
            return std::max(1, static_cast<int>(static_cast<std::int64_t>(side) * edge / longest));
        };
        const auto scaled =
            image->imageInfo().makeWH(scale(image->width()), scale(image->height()));
        image = image->makeScaled(scaled, SkSamplingOptions(SkFilterMode::kLinear));
        if (!image) {
            return {};
        }
    }
    if (dimensions) {
        *dimensions = codec->getOrigin() >= kLeftTop_SkEncodedOrigin
                          ? SkISize::Make(info.height(), info.width())
                          : info.dimensions();
    }
    return image;
}

}
