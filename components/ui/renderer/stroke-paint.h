/**
 * @file stroke-paint.h
 * @brief Cache border paint and shaders for the current view size.
 */

#ifndef XOS_UI_RENDERER_STROKE_PAINT_H
#define XOS_UI_RENDERER_STROKE_PAINT_H

#include "outline-stroke.h"
#include "include/core/SkPaint.h"
#include "include/core/SkShader.h"
#include "include/core/SkSize.h"

namespace XOS::UI::Detail {

/**
 * @brief Optional border, cached linear gradient and cached shadow of a view.
 */
struct StrokePaint {
    /**
     * @brief Style used by the stroke paint.
     */
    OutlineStroke style_;

    /**
     * @brief Paint used by the stroke paint.
     */
    SkPaint paint_;

    /**
     * @brief Reusable shader defined in unit coordinates before mapping to the target bounds.
     */
    sk_sp<SkShader> unit_shader_;

    /**
     * @brief Size used by the stroke paint.
     */
    SkSize size_{0, 0};
};

}  // namespace XOS::UI::Detail

#endif  // XOS_UI_RENDERER_STROKE_PAINT_H
