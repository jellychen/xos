/**
 * @file native-window.h
 * @brief Connects each desktop shell's borrowed drawable to the renderer.
 */

#ifndef NXR_RENDER_PLATFORM_SHELL_NATIVE_WINDOW_H
#define NXR_RENDER_PLATFORM_SHELL_NATIVE_WINDOW_H

#include "../surface.h"
#include "../../../ui/backend/native-drawable.h"

namespace XOS::Nerion::Detail {

/**
 * @brief Wrap the native target for the current platform and require premultiplied alpha.
 * @param native Live window descriptor from the event shell.
 * @return Surface valid until the window closes.
 * @throws std::runtime_error When the shell supplies an incompatible window type.
 */
[[nodiscard]] Surface PresentationSurface(const UI::NativeDrawable& native);

}

#endif
