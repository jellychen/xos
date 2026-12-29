/**
 * @file appkit-shared-raster.mm
 * @brief Shares large AppKit CPU frames with the compositor through IOSurface.
 */

#include "appkit-shared-raster.h"

#include "include/core/SkColorSpace.h"
#include "include/core/SkPixmap.h"

#import <CoreGraphics/CoreGraphics.h>
#import <CoreVideo/CoreVideo.h>
#import <Foundation/Foundation.h>

#include <utility>

namespace XOS::UI::Detail {
namespace {

/**
 * @brief Describe sRGB pixels in the format expected by Core Animation.
 * @return Retained serialization shared by the frame property dictionaries.
 */
id GetRasterColorSpace() {
    static const id properties = [] {
        const auto color = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
        if (!color) {
            return static_cast<id>(nil);
        }
        const auto value = CGColorSpaceCopyPropertyList(color);
        CGColorSpaceRelease(color);
        return CFBridgingRelease(value);
    }();
    return properties;
}

}

/**
 * @brief Publish sRGB as an IOSurface attachment, not just an allocation property.
 * @details WindowServer reads the attachment when it composites layer contents.
 * Without it the same RGB bytes can change color between a drawable and a shared frame.
 * @param width Horizontal extent in the target coordinate space.
 * @param height Vertical extent in the target coordinate space.
 * @param cpuWrites Cpu writes.
 * @return A retained surface, or null on allocation failure.
 */
IOSurfaceRef CreateDisplaySurface(int width, int height, bool cpuWrites) {
    @autoreleasepool {
        const id colorSpace = GetRasterColorSpace();
        if (!colorSpace || width <= 0 || height <= 0) {
            return nullptr;
        }
        const auto properties = @{
            (__bridge NSString*)kIOSurfaceWidth : @(width),
            (__bridge NSString*)kIOSurfaceHeight : @(height),
            (__bridge NSString*)kIOSurfaceBytesPerElement : @4,
            (__bridge NSString*)kIOSurfacePixelFormat : @(kCVPixelFormatType_32BGRA)
        };
        IOSurfaceRef backing = nullptr;
#if defined(__aarch64__)
        if (cpuWrites) {
            NSMutableDictionary* cached                     = [properties mutableCopy];
            cached[(__bridge NSString*)kIOSurfaceCacheMode] = @(kIOSurfaceMapWriteThruCache);
            backing = IOSurfaceCreate((__bridge CFDictionaryRef)cached);
        }
#else
        (void)cpuWrites;
#endif
        if (!backing) {
            backing = IOSurfaceCreate((__bridge CFDictionaryRef)properties);
        }
        if (backing) {
            IOSurfaceSetValue(backing, kIOSurfaceColorSpace, (__bridge CFTypeRef)colorSpace);
        }
        return backing;
    }
}

/**
 * @brief Release any shared image still held by this renderer.
 */
AppKitSharedRaster::~AppKitSharedRaster() {
    Finish();
}

/**
 * @brief Acquire storage for CPU writes that no native or Skia consumer can still read.
 * @param metrics Current drawable dimensions in backing pixels.
 * @param opaque True when Skia can treat the frame as opaque.
 * @return Writable CPU drawable, or empty on the bitmap path or allocation failure.
 */
sk_sp<SkSurface> AppKitSharedRaster::Acquire(WindowMetrics metrics, bool opaque) {
    if (HasFrame()) {
        return {};
    }
    const auto info = SkImageInfo::Make(
        metrics.pixel_width_,
        metrics.pixel_height_,
        kBGRA_8888_SkColorType,
        opaque ? kOpaque_SkAlphaType : kPremul_SkAlphaType,
        SkColorSpace::MakeSRGB());

    /*
     * Keep the reusable bitmap path for frequent geometry changes in medium-sized windows.
     * Large frames already benefit from sharing even when the drawable size changes every frame.
     */
    constexpr std::size_t kStableThreshold = 8 * 1024 * 1024;
    constexpr std::size_t kResizeThreshold = 16 * 1024 * 1024;
    const auto            size             = info.dimensions();
    const bool            resize           = std::exchange(previous_size_, size) != size;
    const auto            threshold        = resize ? kResizeThreshold : kStableThreshold;
    const auto            bytes            = info.computeMinByteSize();
    if (presentation_failed_ || info.isEmpty() || bytes < threshold ||
        SkImageInfo::ByteSizeOverflowed(bytes)) {
        pool_      = {};
        displayed_ = 0;
        return {};
    }
    for (auto& item : pool_) {
        if (item && (IOSurfaceGetWidth(item.get()) != static_cast<std::size_t>(info.width()) ||
                     IOSurfaceGetHeight(item.get()) != static_cast<std::size_t>(info.height()))) {
            item.reset();
        }

        /*
         * Keep storage exclusive while its prior Skia wrapper or the display server can read it.
         */
        if (!frame_ && item && item.use_count() == 1 && IOSurfaceGetID(item.get()) != displayed_ &&
            !IOSurfaceIsInUse(item.get())) {
            frame_ = std::move(item);
        }
    }
    if (!frame_) {
        auto backing = CreateDisplaySurface(info.width(), info.height(), true);
        if (!backing) {
            return {};
        }
        frame_ = Backing(backing, CFRelease);
    }
    if (IOSurfaceLock(frame_.get(), 0, nullptr) != KERN_SUCCESS) {
        Finish();
        return {};
    }
    writing_     = true;
    auto lease   = std::make_unique<Backing>(frame_);
    auto surface = SkSurfaces::WrapPixels(
        info,
        IOSurfaceGetBaseAddress(frame_.get()),
        IOSurfaceGetBytesPerRow(frame_.get()),
        [](void*, void* backing) { delete static_cast<Backing*>(backing); },
        lease.get());
    if (!surface) {
        Finish();
        return {};
    }
    static_cast<void>(lease.release());
    return surface;
}

/**
 * @brief Check whether the active paint is drawing into an IOSurface.
 * @return True while this renderer owns the frame.
 */
bool AppKitSharedRaster::HasFrame() const noexcept {
    return frame_ != nullptr;
}

/**
 * @brief Seal the pixel writes before assigning the surface to the native layer.
 * @param pixels Borrowed CPU drawable to verify against the current native storage.
 * @return Current immutable image, or null to retry through the bitmap renderer.
 */
IOSurfaceRef AppKitSharedRaster::Publish(const SkPixmap& pixels) noexcept {
    if (!writing_ || pixels.addr() != IOSurfaceGetBaseAddress(frame_.get()) ||
        IOSurfaceUnlock(frame_.get(), 0, nullptr) != KERN_SUCCESS) {
        presentation_failed_ = true;
        return nullptr;
    }
    writing_ = false;
    return frame_.get();
}

/**
 * @brief Cache a surface only after observing a native reader for this publication.
 */
void AppKitSharedRaster::ObservePresentation() noexcept {
    displayed_ = IOSurfaceGetID(frame_.get());
    if (!IOSurfaceIsInUse(frame_.get())) {
        /*
         * A deferred transaction may not have taken its native reference yet.
         */
        return;
    }
    constexpr std::size_t kPoolBytes = 128 * 1024 * 1024;
    Backing*              slot       = nullptr;
    std::size_t           cached     = 0;
    for (auto& item : pool_) {
        if (item) {
            cached += IOSurfaceGetAllocSize(item.get());
        } else if (!slot) {
            slot = &item;
        }
    }
    if (slot && IOSurfaceGetAllocSize(frame_.get()) <= kPoolBytes - cached) {
        *slot = frame_;
    }
}

/**
 * @brief Close the write scope of any skipped frame and retire the current reference.
 */
void AppKitSharedRaster::Finish() noexcept {
    if (frame_) {
        if (writing_) {
            IOSurfaceUnlock(frame_.get(), 0, nullptr);
            writing_ = false;
        }
        frame_.reset();
    }
}

}
