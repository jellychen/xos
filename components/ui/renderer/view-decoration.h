/**
 * @file view-decoration.h
 * @brief Defines optional paint data allocated only by decorated views.
 */

#ifndef NXR_UI_RENDERER_VIEW_DECORATION_H
#define NXR_UI_RENDERER_VIEW_DECORATION_H

#include "include/core/SkColor.h"
#include "include/core/SkMaskFilter.h"
#include "include/core/SkPoint.h"
#include "include/core/SkSize.h"
#include "include/core/SkShader.h"

#include <array>
#include <optional>

namespace XOS::UI::Detail {

/**
 * @brief Optional border, cached linear gradient and cached shadow of a view.
 */
struct ViewDecoration {
    /**
     * @brief Inner border thickness in logical pixels.
     */
    float border_width_ = 0;

    /**
     * @brief Border color in sRGB.
     */
    SkColor border_color_ = SK_ColorTRANSPARENT;

    /**
     * @brief Active gradient angle in degrees, with zero pointing right.
     */
    std::optional<float> gradient_angle_;

    /**
     * @brief Colors at the beginning and end of the gradient.
     */
    std::array<SkColor, 2> gradient_colors_{};

    /**
     * @brief Size for which the cached local gradient was last constructed.
     */
    SkSize gradient_size_ = SkSize::Make(0, 0);

    /**
     * @brief Shader reused until the color, angle, or local dimensions change.
     */
    sk_sp<SkShader> gradient_shader_;

    /**
     * @brief Distance from the outline to the shadow in local logical pixels.
     */
    SkPoint shadow_offset_ = SkPoint::Make(0, 0);

    /**
     * @brief Standard deviation of the shadow blur in logical pixels.
     */
    float shadow_sigma_ = 0;

    /**
     * @brief Shadow color, with alpha zero when disabled.
     */
    SkColor shadow_color_ = SK_ColorTRANSPARENT;

    /**
     * @brief Cached Skia blur mask, null for an unblurred shadow.
     */
    sk_sp<SkMaskFilter> shadow_filter_;
};

}

#endif
