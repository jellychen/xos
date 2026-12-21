/**
 * @file surface.h
 * @brief Retains an Android native window for Nerion presentation.
 */

#ifndef NXR_RENDER_PLATFORM_ANDROID_SURFACE_H
#define NXR_RENDER_PLATFORM_ANDROID_SURFACE_H

#include "../surface.h"

struct ANativeWindow;

namespace XOS::Nerion {

/**
 * @brief Acquire a native window reference until its last Surface owner releases it.
 * @param window Live window supplied by NativeActivity or converted from a Java Surface.
 * @return Retained presentation window usable with system EGL or Vulkan.
 * @throws std::invalid_argument If the host supplied a null window.
 */
[[nodiscard]] Surface AndroidWindowSurface(ANativeWindow* window);

}  // namespace XOS::Nerion
#endif
