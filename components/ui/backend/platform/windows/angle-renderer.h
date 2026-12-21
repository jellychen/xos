/**
 * @file angle-renderer.h
 * @brief Creates Win32 GPU drawables using the application-bundled ANGLE runtime.
 */

#ifndef NXR_UI_BACKEND_PLATFORM_WINDOWS_ANGLE_RENDERER_H
#define NXR_UI_BACKEND_PLATFORM_WINDOWS_ANGLE_RENDERER_H

#include "win32-gpu-renderer.h"

namespace XOS::UI::Detail {

/**
 * @brief Initialize the selected ANGLE backend on a new Win32 drawable.
 * @param window Live host HWND.
 * @param layered Whether the EGL drawable must preserve composited alpha.
 * @param backend ANGLE Vulkan or ANGLE D3D.
 * @return Owned GPU renderer, or empty if the installed ANGLE cannot create one.
 */
[[nodiscard]] std::unique_ptr<Win32GpuRenderer>
CreateAngleRenderer(HWND window, bool layered, Win32GpuBackend backend);

}

#endif
