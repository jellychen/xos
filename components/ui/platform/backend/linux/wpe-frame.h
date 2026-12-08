/**
 * @file wpe-frame.h
 * @brief Imports WPE frames into renderer-owned Skia images.
 */

#ifndef NXR_UI_PLATFORM_BACKEND_LINUX_WPE_FRAME_H
#define NXR_UI_PLATFORM_BACKEND_LINUX_WPE_FRAME_H

#if defined(NXR_UI_WPE)

#include "include/core/SkImage.h"

#include <wpe/wpe-platform.h>

class SkCanvas;

namespace XOS::UI::Detail {

/**
 * @brief Consume an exported frame and balance WPE presentation and release notifications.
 * @param canvas Window canvas whose GLES context is currently bound.
 * @param view Borrowed WPE view producing the buffer.
 * @param buffer Borrowed exported frame.
 * @return Scene-owned Skia image, or empty for a frame the current renderer cannot import.
 */
[[nodiscard]] sk_sp<SkImage> ConsumeWpeFrame(SkCanvas& canvas, WPEView* view, WPEBuffer* buffer);

}

#endif
#endif
