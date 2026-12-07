/**
 * @file appkit-raster-image.mm
 * @brief Wraps immutable BGRA rasters for AppKit without copying pixel data.
 */

#include "appkit-raster-image.h"

#include "include/core/SkImage.h"
#include "include/core/SkPixmap.h"

namespace XOS::UI::Detail {

/**
 * @brief Transfer a reference to the raster into a Core Graphics pixel provider.
 * @param raster Borrowed immutable BGRA image.
 * @param opaque True to present without per-pixel alpha.
 * @return Retained native image for the layer, or null on failure.
 */
CGImageRef CreateAppKitRasterImage(const SkImage& raster, bool opaque) {
    SkPixmap pixels;
    if (!raster.peekPixels(&pixels) || pixels.colorType() != kBGRA_8888_SkColorType ||
        (!opaque && pixels.alphaType() == kUnpremul_SkAlphaType)) {
        return nullptr;
    }
    raster.ref();
    const auto provider = CGDataProviderCreateWithData(
        const_cast<SkImage*>(&raster),
        pixels.addr(),
        pixels.computeByteSize(),
        [](void* image, const void*, std::size_t) { static_cast<const SkImage*>(image)->unref(); });
    if (!provider) {
        raster.unref();
        return nullptr;
    }
    const auto color = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
    if (!color) {
        CGDataProviderRelease(provider);
        return nullptr;
    }
    const auto alpha = opaque || pixels.alphaType() == kOpaque_SkAlphaType
                           ? kCGImageAlphaNoneSkipFirst
                           : kCGImageAlphaPremultipliedFirst;
    const auto bitmap =
        static_cast<CGBitmapInfo>(kCGBitmapByteOrder32Little) | static_cast<CGBitmapInfo>(alpha);
    const auto image = CGImageCreate(
        pixels.width(),
        pixels.height(),
        8,
        32,
        pixels.rowBytes(),
        color,
        bitmap,
        provider,
        nullptr,
        false,
        kCGRenderingIntentDefault);
    CGColorSpaceRelease(color);
    CGDataProviderRelease(provider);
    return image;
}

}
