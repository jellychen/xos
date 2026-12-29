/**
 * @file mask-paint.h
 * @brief Cache a view mask shader for its resolved bounds.
 */

#ifndef XOS_UI_RENDERER_MASK_PAINT_H
#define XOS_UI_RENDERER_MASK_PAINT_H

#include "background-fill.h"
#include "include/core/SkShader.h"
#include "include/core/SkSize.h"

namespace XOS::UI::Detail {

/**
 * @brief Cache a view mask shader for its resolved bounds.
 */
struct MaskPaint {
    /**
     * @brief Style used by the mask paint.
     */
    BackgroundFill style_;

    /**
     * @brief Reusable shader defined in unit coordinates before mapping to the target bounds.
     */
    sk_sp<SkShader> unit_shader_;

    /**
     * @brief Size used by the mask paint.
     */
    SkSize size_{0, 0};
};

}  // namespace XOS::UI::Detail

#endif  // XOS_UI_RENDERER_MASK_PAINT_H
