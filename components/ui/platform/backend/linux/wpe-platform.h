/**
 * @file wpe-platform.h
 * @brief Connects WPE's frame producer to a desktop scene renderer.
 */

#ifndef NXR_UI_PLATFORM_BACKEND_LINUX_WPE_PLATFORM_H
#define NXR_UI_PLATFORM_BACKEND_LINUX_WPE_PLATFORM_H

#if defined(NXR_UI_WPE)

#include <EGL/egl.h>
#include <wpe/wpe-platform.h>

namespace XOS::UI::Detail {

/**
 * @brief Receives one borrowed WPE frame on the browser's UI thread.
 */
using WpeFrameCallback = void (*)(void*, WPEBuffer*);

/**
 * @brief Create a WPE display with buffer formats supported by the window renderer.
 * @param graphics Borrowed desktop EGL display, or EGL_NO_DISPLAY for shared memory.
 * @return Owned WPE display, or null on setup failure.
 */
[[nodiscard]] WPEDisplay* CreateWpeDisplay(EGLDisplay graphics);

/**
 * @brief Replace the frame callback installed on a view from CreateWpeDisplay.
 * @param view Borrowed view created by this platform.
 * @param callback Frame callback, or null to stop delivery.
 * @param data Opaque callback context.
 */
void BindWpeFrames(WPEView* view, WpeFrameCallback callback, void* data);

}

#endif
#endif
