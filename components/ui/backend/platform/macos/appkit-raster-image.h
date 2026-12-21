/**
 * @file appkit-raster-image.h
 * @brief Exposes immutable Skia pixels to a Core Animation layer.
 */

#ifndef NXR_UI_BACKEND_PLATFORM_MACOS_APPKIT_RASTER_IMAGE_H
#define NXR_UI_BACKEND_PLATFORM_MACOS_APPKIT_RASTER_IMAGE_H

#import <CoreGraphics/CoreGraphics.h>

class SkImage;

namespace XOS::UI::Detail {

/**
 * @brief Wrap an immutable Skia BGRA raster without copying its pixels.
 * @param raster Borrowed image retained by the returned Core Graphics provider.
 * @param opaque True when the destination may ignore alpha.
 * @return Retained Core Graphics image, or null for an unsupported raster.
 */
[[nodiscard]] CGImageRef CreateAppKitRasterImage(const SkImage& raster, bool opaque);

}

#endif
