/**
 * @file box-shadow-paint.h
 * @brief Retain the blur filter associated with a shadow style.
 */

#ifndef XOS_UI_RENDERER_BOX_SHADOW_PAINT_H
#define XOS_UI_RENDERER_BOX_SHADOW_PAINT_H

#include "box-shadow.h"
#include "include/core/SkMaskFilter.h"

namespace XOS::UI::Detail {

/**
 * @brief Retains the blur mask for a configured shadow between frames.
 */
struct BoxShadowPaint {
    /**
     * @brief Geometry and color supplied with the shadow stack.
     */
    BoxShadow style_;

    /**
     * @brief Cached Skia mask filter, or empty for a hard edge.
     */
    sk_sp<SkMaskFilter> filter_;
};

}  // namespace XOS::UI::Detail

#endif  // XOS_UI_RENDERER_BOX_SHADOW_PAINT_H
