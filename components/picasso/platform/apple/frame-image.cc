/**
 * @file frame-image.cc
 * @brief Retained CPU frame snapshots for layer and WatchKit presentation.
 */

#include "frame-image.h"
#include "../../core/failure.h"

#include <CoreFoundation/CFData.h>
#include <CoreGraphics/CGColorSpace.h>
#include <CoreGraphics/CGDataProvider.h>
#include <stdexcept>
#include <utility>

namespace XOS::Picasso::Detail {

/**
 * @brief Copies the submitted frame before the canvas can reuse its pixels.
 * @param image Nonempty native raster with the actual backing stride.
 * @return Owned snapshot suitable for presentation after the draw completes.
 */
FrameImage CreateFrameImage(const Image& image) {
    if (!std::in_range<CFIndex>(image.Pixels().size_bytes())) {
        Detail::Fail<std::length_error>("Picasso frame exceeds Core Graphics data size");
    }

    /*
     * The layer can draw asynchronously. Allocate a standalone frame so a later
     * canvas draw cannot change the image while Core Graphics is presenting it.
     */
    const std::unique_ptr<std::remove_pointer_t<CFDataRef>, decltype(&CFRelease)> data(
        CFDataCreate(
            kCFAllocatorDefault,
            reinterpret_cast<const UInt8*>(image.Pixels().data()),
            static_cast<CFIndex>(image.Pixels().size_bytes())),
        CFRelease);
    if (!data) {
        Detail::Fail<std::bad_alloc>("Picasso allocation failed");
    }
    const std::
        unique_ptr<std::remove_pointer_t<CGDataProviderRef>, decltype(&CGDataProviderRelease)>
            provider(CGDataProviderCreateWithCFData(data.get()), CGDataProviderRelease);
    const std::unique_ptr<std::remove_pointer_t<CGColorSpaceRef>, decltype(&CGColorSpaceRelease)>
        color(CGColorSpaceCreateWithName(kCGColorSpaceSRGB), CGColorSpaceRelease);
    if (!provider || !color) {
        Detail::Fail<std::bad_alloc>("Picasso allocation failed");
    }
    FrameImage frame(
        CGImageCreate(
            static_cast<std::size_t>(image.Width()),
            static_cast<std::size_t>(image.Height()),
            8,
            32,
            image.RowBytes(),
            color.get(),
            static_cast<CGBitmapInfo>(
                kCGBitmapByteOrder32Host |
                static_cast<CGBitmapInfo>(kCGImageAlphaPremultipliedFirst)),
            provider.get(),
            nullptr,
            false,
            kCGRenderingIntentDefault),
        CGImageRelease);
    if (!frame) {
        Detail::Fail<std::bad_alloc>("Picasso allocation failed");
    }
    return frame;
}

}
