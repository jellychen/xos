/**
 * @file image.mm
 * @brief Use macOS ImageIO for bounded previews of camera and desktop image formats.
 */

#include "../image.h"
#include <include/core/SkBitmap.h>
#import <Foundation/Foundation.h>
#import <ImageIO/ImageIO.h>

namespace XOS::PocketFolder::Platform {

/**
 * @brief Downsample before allocating application pixels and keep the result independent of the
 * source.
 * @param bytes Encoded image held by the caller.
 * @param edge Maximum output dimension.
 * @param dimensions Optional source dimensions after EXIF rotation.
 * @return The first frame in sRGB with premultiplied alpha.
 */
sk_sp<SkImage> ImageThumbnail(std::string_view bytes, int edge, SkISize* dimensions) {
    @autoreleasepool {
        NSData*       data    = [NSData dataWithBytesNoCopy:const_cast<char*>(bytes.data())
                                                     length:bytes.size()
                                               freeWhenDone:NO];
        NSDictionary* options = @{
            (__bridge NSString*)kCGImageSourceShouldCache : @NO,
            (__bridge NSString*)kCGImageSourceCreateThumbnailFromImageAlways : @YES,
            (__bridge NSString*)kCGImageSourceCreateThumbnailWithTransform : @YES,
            (__bridge NSString*)kCGImageSourceThumbnailMaxPixelSize : @(edge)
        };
        auto source = CGImageSourceCreateWithData(
            (__bridge CFDataRef)data, (__bridge CFDictionaryRef)options);
        if (!source) {
            return {};
        }
        NSDictionary* properties =
            CFBridgingRelease(CGImageSourceCopyPropertiesAtIndex(source, 0, nullptr));
        const auto width =
            [properties[(__bridge NSString*)kCGImagePropertyPixelWidth] longLongValue];
        const auto height =
            [properties[(__bridge NSString*)kCGImagePropertyPixelHeight] longLongValue];
        const auto orientation =
            [properties[(__bridge NSString*)kCGImagePropertyOrientation] intValue];
        if (width < 1 || height < 1 || width > (80LL * 1024 * 1024) / height ||
            CGImageSourceGetStatusAtIndex(source, 0) != kCGImageStatusComplete) {
            CFRelease(source);
            return {};
        }
        auto image =
            CGImageSourceCreateThumbnailAtIndex(source, 0, (__bridge CFDictionaryRef)options);
        CFRelease(source);
        if (!image) {
            return {};
        }
        const auto w = CGImageGetWidth(image);
        const auto h = CGImageGetHeight(image);
        SkBitmap   pixels;
        // The Core Graphics context writes little-endian premultiplied ARGB.
        // Describe the resulting BGRA bytes explicitly even on RGBA Skia builds.
        if (w == 0 || h == 0 || w > static_cast<size_t>(edge) || h > static_cast<size_t>(edge) ||
            !pixels.tryAllocPixels(
                SkImageInfo::Make(
                    static_cast<int>(w),
                    static_cast<int>(h),
                    kBGRA_8888_SkColorType,
                    kPremul_SkAlphaType))) {
            CGImageRelease(image);
            return {};
        }
        auto color   = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
        auto context = CGBitmapContextCreate(
            pixels.getPixels(),
            w,
            h,
            8,
            pixels.rowBytes(),
            color,
            static_cast<CGBitmapInfo>(kCGImageAlphaPremultipliedFirst) |
                kCGBitmapByteOrder32Little);
        CGColorSpaceRelease(color);
        if (!context) {
            CGImageRelease(image);
            return {};
        }
        CGContextSetBlendMode(context, kCGBlendModeCopy);
        CGContextDrawImage(context, CGRectMake(0, 0, w, h), image);
        CGContextRelease(context);
        CGImageRelease(image);
        if (dimensions) {
            const bool rotated = orientation >= 5 && orientation <= 8;
            *dimensions        = SkISize::Make(
                static_cast<int>(rotated ? height : width),
                static_cast<int>(rotated ? width : height));
        }
        pixels.setImmutable();
        return SkImages::RasterFromBitmap(pixels);
    }
}

}  // namespace XOS::PocketFolder::Platform
