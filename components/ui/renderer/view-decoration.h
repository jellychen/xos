/**
 * @file view-decoration.h
 * @brief Defines optional paint data allocated only by decorated views.
 */

#ifndef NXR_UI_RENDERER_VIEW_DECORATION_H
#define NXR_UI_RENDERER_VIEW_DECORATION_H

#include "layer-color-matrix.h"
#include "mask-paint.h"
#include "stroke-paint.h"
#include "box-shadow-paint.h"
#include "box-shadow.h"
#include "../backend/window-backdrop.h"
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
 * @brief Optional paint effects kept separate from the common element state.
 */
struct ViewDecoration {
    /**
     * @brief Only populated by a detached layout root before its native surface is created.
     */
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

    /**
     * @brief Only allocated for custom fill stacks. The unit shader survives resizes.
     */
    std::vector<BackgroundFill> fills_;

    /**
     * @brief Reusable shader defined in unit coordinates before mapping to the target bounds.
     */
    sk_sp<SkShader> unit_shader_;

    /**
     * @brief Cached shadow layers in front-to-back order.
     */
    std::vector<BoxShadowPaint> shadows_;

    /**
     * @brief True when at least one visible layer can extend outside the element.
     */
    bool has_outer_shadows_ = false;

    /**
     * @brief Outline layers drawn around the element bounds.
     */
    std::vector<StrokePaint> strokes_;

    /**
     * @brief Extra extent required outside the bounds to contain strokes.
     */
    float stroke_outset_ = 0;

    /**
     * @brief Whether any outline needs destination-dependent blending.
     */
    bool has_blended_stroke_ = false;

    /**
     * @brief Determine whether the view decoration has outer paint.
     * @return True when the view decoration has outer paint.
     */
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

    /**
     * @brief Optional path restricting visible content to the requested shape.
     */
    std::unique_ptr<SkPath> clip_path_;

    /**
     * @brief Coverage applied to the completed layer.
     */
    sk_sp<SkShader> alpha_mask_;

    /**
     * @brief Exclusively owned mask paint released with the view decoration.
     */
    std::unique_ptr<MaskPaint> mask_paint_;

    /**
     * @brief Filter applied before compositing the layer.
     */
    sk_sp<SkImageFilter> layer_filter_;

    /**
     * @brief Exclusively owned layer color released with the view decoration.
     */
    std::unique_ptr<LayerColorMatrix> layer_color_;

    /**
     * @brief Standard deviation of the layer blur.
     */
    float layer_sigma_ = 0;

    /**
     * @brief Blend operation combining the layer with the destination.
     */
    SkBlendMode layer_blend_ = SkBlendMode::kSrcOver;
};

}

#endif
