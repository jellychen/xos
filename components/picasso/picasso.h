/**
 * @file picasso.h
 * @brief Public entry point for Picasso drawing.
 */

#ifndef XOS_PICASSO_PICASSO_H
#define XOS_PICASSO_PICASSO_H

#include "core/canvas.h"
#include "core/canvas-recorder.h"
#include "core/failure.h"
#include "platform/platform.h"
#include "core/framebuffer-surface.h"
#include "images/image.h"
#include "images/image-snapshot.h"
#include "geometry/path-operation.h"
#include "geometry/region.h"
#include "effect/color-filter.h"
#include "effect/drop-shadow.h"
#include "effect/image-effects.h"
#include "effect/gaussian-blur.h"
#include "effect/blur-workspace.h"

#if defined(XOS_PICASSO_HAS_APPKIT)
#include "platform/macos/appkit-window-surface.h"
#elif defined(XOS_PICASSO_HAS_UIKIT)
#include "platform/ios/uikit-window-surface.h"
#elif defined(XOS_PICASSO_HAS_WATCHKIT)
#include "platform/watchos/watchkit-window-surface.h"
#elif defined(XOS_PICASSO_HAS_ANDROID_WINDOW)
#include "platform/android/android-window-surface.h"
#elif defined(XOS_PICASSO_HAS_HARMONY_WINDOW)
#include "platform/harmony/harmony-window-surface.h"
#elif defined(XOS_PICASSO_HAS_WIN32)
#include "platform/windows/win32-window-surface.h"
#elif defined(XOS_PICASSO_HAS_HAIKU)
#include "platform/haiku/haiku-window-surface.h"
#elif defined(XOS_PICASSO_HAS_WEB_CANVAS)
#include "platform/emscripten/web-canvas-surface.h"
#endif

#if defined(XOS_PICASSO_HAS_X11)
#include "platform/linux/x11-window-surface.h"
#endif

#if defined(XOS_PICASSO_HAS_WAYLAND)
#include "platform/linux/wayland-window-surface.h"
#endif

#if defined(XOS_PICASSO_HAS_ESP32_DISPLAY)
#include "platform/esp32/esp32-display-surface.h"
#endif

#if defined(XOS_PICASSO_HAS_GLM)
#include "geometry/glm-transform.h"
#endif

#if defined(XOS_PICASSO_HAS_SVG)
#include "svg/svg-document.h"
#endif

#if defined(XOS_PICASSO_HAS_FONTS)
#include "font/glyph-cache.h"
#include "font/text-layout.h"
#include "font/true-type-font.h"
#endif

#endif
