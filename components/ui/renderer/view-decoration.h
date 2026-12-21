/**
 * @file view-decoration.h
 * @brief Defines optional paint data allocated only by decorated views.
 */

#ifndef NXR_UI_RENDERER_VIEW_DECORATION_H
#define NXR_UI_RENDERER_VIEW_DECORATION_H

#include "box-shadow.h"
#include "backend/window-backdrop.h"
#include "background-fill.h"

#include "include/core/SkColor.h"
#include "include/core/SkImageFilter.h"
#include "include/core/SkMaskFilter.h"
#include "include/core/SkPoint.h"
#include "include/core/SkPath.h"
#include "include/core/SkPaint.h"
#include <memory>
#include "include/core/SkSize.h"
#include "include/core/SkShader.h"

#include "include/core/SkColorFilter.h"

#include <array>
#include <optional>
#include <vector>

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

/**
 * @brief Optional border, cached linear gradient and cached shadow of a view.
 */
struct StrokePaint {
    OutlineStroke style_;
    SkPaint paint_;
    sk_sp<SkShader> unit_shader_;
    SkSize size_{0, 0};
};

struct MaskPaint {
    BackgroundFill style_;
    sk_sp<SkShader> unit_shader_;
    SkSize size_{0, 0};
};

struct LayerColorMatrix {
    std::array<float, 20> values_;
    sk_sp<SkColorFilter> filter_;
};

struct ViewDecoration {
    // Only populated by a detached layout root before its native surface is created.
    WindowBackdrop window_backdrop_ = WindowBackdrop::NONE;


    /**
     * @brief Inner border thickness in its current unit.
     */
    float border_width_ = 0;

    /**
     * @brief True when the border thickness is measured in physical pixels.
     */
    bool border_physical_ = false;

    /**
     * @brief Border color in sRGB.
     */
    SkColor border_color_ = SK_ColorTRANSPARENT;

    /**
     * @brief Nonuniform corner radii, clockwise from top left in logical pixels.
     */
    std::optional<std::array<float, 4>> corner_radii_;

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

    // Only allocated for custom fill stacks. The unit shader survives resizes.
    std::vector<BackgroundFill> fills_;
    sk_sp<SkShader> unit_shader_;

    /**
     * @brief Cached shadow layers in front-to-back order.
     */
    std::vector<BoxShadowPaint> shadows_;

    /**
     * @brief True when at least one visible layer can extend outside the element.
     */
    bool has_outer_shadows_ = false;
    std::vector<StrokePaint> strokes_;
    float stroke_outset_ = 0;
    bool has_blended_stroke_ = false;
    [[nodiscard]] bool HasOuterPaint() const noexcept {
        return has_outer_shadows_ || stroke_outset_ > 0;
    }

    /**
     * @brief True when at least one visible layer paints above the background.
     */
    bool has_inset_shadows_ = false;

    /**
     * @brief Standard deviation of the backdrop blur in logical pixels.
     */
    float backdrop_sigma_ = 0;

    /**
     * @brief Cached filter for previously painted content behind the view.
     */
    sk_sp<SkImageFilter> backdrop_filter_;

    std::unique_ptr<SkPath> clip_path_;
    sk_sp<SkShader> alpha_mask_;
    std::unique_ptr<MaskPaint> mask_paint_;
    sk_sp<SkImageFilter> layer_filter_;
    std::unique_ptr<LayerColorMatrix> layer_color_;
    float layer_sigma_ = 0;
    SkBlendMode layer_blend_ = SkBlendMode::kSrcOver;
};

}

#endif
