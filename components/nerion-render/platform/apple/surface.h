/**
 * @file surface.h
 * @brief Wrap a retained Apple layer and update the drawable scale.
 */

#ifndef NXR_RENDER_PLATFORM_APPLE_SURFACE_H
#define NXR_RENDER_PLATFORM_APPLE_SURFACE_H

#include "../../core/pixel-size.h"
#include "../surface.h"

namespace XOS::Nerion {

/**
 * @brief Wraps an Apple presentation layer and retains it while the surface is in use.
 * @param layer Pointer to a live CAMetalLayer or a CAEAGLLayer in a native iOS GLES build.
 * @return Surface that retains the layer until its last use.
 */
[[nodiscard]] Surface AppleLayerSurface(void* layer);

}  // namespace XOS::Nerion

namespace XOS::Nerion::Detail {

/**
 * @brief Set the native drawable size and point-to-pixel scale before backend presentation.
 */
void ResizeAppleLayer(const Surface& surface, PixelSize extent, float pixelRatio) noexcept;

}  // namespace XOS::Nerion::Detail
#endif
