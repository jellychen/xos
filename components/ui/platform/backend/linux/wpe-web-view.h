/**
 * @file wpe-web-view.h
 * @brief Creates the WPE browser shared by both Linux window backends.
 */

#ifndef NXR_UI_PLATFORM_BACKEND_LINUX_WPE_WEB_VIEW_H
#define NXR_UI_PLATFORM_BACKEND_LINUX_WPE_WEB_VIEW_H

#include "platform/native-web-view.h"

#include <EGL/egl.h>

#include <memory>

namespace XOS::UI::Detail {

/**
 * @brief Create a scene-backed browser for the window's currently bound renderer.
 * @param ready Initialization callback on the owning UI thread.
 * @param graphics Window EGL display, or EGL_NO_DISPLAY for CPU rendering.
 * @return Browser instance, or null if WPE support or startup failed.
 */
[[nodiscard]] std::shared_ptr<NativeWebView> CreateWpeWebView(
    NativeWebView::ReadyCallback ready,
    EGLDisplay                   graphics = EGL_NO_DISPLAY);

}

#endif
