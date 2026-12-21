/**
 * @file cgl-window-layer.h
 * @brief Adapt the pixel-sized ANGLE CGL swap layer to a point-sized AppKit window.
 */

#ifndef NXR_RENDER_ADAPTER_GLES_MACOS_CGL_WINDOW_LAYER_H
#define NXR_RENDER_ADAPTER_GLES_MACOS_CGL_WINDOW_LAYER_H

#include "../../../../core/pixel-size.h"

#include <memory>

namespace XOS::Nerion::Detail {

/**
 * @brief Mount an unscaled EGL window inside a display-scaled container.
 * @param parent Borrowed host CAMetalLayer.
 * @return EGL native window whose owner removes the container after EGL releases its surface.
 */
[[nodiscard]] std::shared_ptr<void> CreateCglWindowLayer(void* parent);

/**
 * @brief Fit the CGL pixel grid to the logical bounds without resampling on Retina.
 * @param window Private EGL window returned by CreateCglWindowLayer.
 * @param size Physical size of the drawable.
 * @param ratio Physical pixels per logical point.
 */
void ResizeCglWindowLayer(void* window, PixelSize size, float ratio) noexcept;

/**
 * @brief Give the CGL swap layer the same source color profile as its host.
 * @param window EGL native window after successful eglCreateWindowSurface.
 */
void SetCglWindowColorSpace(void* window) noexcept;

}  // namespace XOS::Nerion::Detail

#endif
