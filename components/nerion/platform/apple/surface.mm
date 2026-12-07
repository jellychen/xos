/**
 * @file surface.mm
 * @brief Bridges a host CAMetalLayer into the NXR surface type.
 */

#include "surface.h"

#import <QuartzCore/CAMetalLayer.h>
#import <QuartzCore/CATransaction.h>

#include <stdexcept>

namespace XOS::Nerion {

/**
 * @brief Wrap an Objective-C layer for the platform-neutral SDK, balancing a retained bridge at
 * release.
 * @param layer Layer selected for the draw or copy.
 * @return Surface configuration returned by the operation.
 */
Surface AppleLayerSurface(void* layer) {
    // Untyped host pointer recovered for Objective-C type validation.
    id object = (__bridge id)layer;
    if (![object isKindOfClass:CAMetalLayer.class]) {
        throw std::invalid_argument("Expected a CAMetalLayer");
    }
    // Retention token that balances exactly one bridge retain.
    std::shared_ptr<void> owner((__bridge_retained void*)object, [](void* value) {
        CFRelease(static_cast<CFTypeRef>(value));
    });
    return Surface::Retain(SurfaceKind::APPLE_LAYER, std::move(owner));
}

}  // namespace XOS::Nerion

namespace XOS::Nerion::Detail {

/**
 * @brief Set the native drawable size and point-to-pixel scale before backend presentation.
 * @param surface Host surface or layer used by the renderer.
 * @param extent Image dimensions in pixels.
 * @param pixelRatio Physical pixels per logical point.
 */
void ResizeAppleLayer(const Surface& surface, PixelSize extent, float pixelRatio) noexcept {
    if (surface.Kind() != SurfaceKind::APPLE_LAYER || extent.width_ == 0 || extent.height_ == 0) {
        return;
    }
    id object = (__bridge id)surface.NativeHandle();
    if (![object isKindOfClass:CALayer.class]) {
        return;
    }
    CALayer* layer = object;
    // Apply the host's extent and scale before drawable acquisition. ANGLE computes its window
    // buffer size from the layer bounds times contentsScale.
    [CATransaction begin];
    [CATransaction setDisableActions:YES];
    layer.contentsScale = pixelRatio;
    if ([layer isKindOfClass:CAMetalLayer.class]) {
        ((CAMetalLayer*)layer).drawableSize = CGSizeMake(extent.width_, extent.height_);
    }
    [CATransaction commit];
}

}  // namespace XOS::Nerion::Detail
