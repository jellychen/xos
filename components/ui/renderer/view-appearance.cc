/**
 * @file view-appearance.cc
 * @brief Implements common Skia backgrounds, rounded clips and inside borders.
 */

#include "../view/base/element.h"

#include "view-decoration.h"
#include "paint-border-style.h"

#include "include/core/SkBlurTypes.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkPaint.h"
#include "include/core/SkRRect.h"
#if __has_include("include/effects/SkGradient.h")
#include "include/effects/SkGradient.h"
#else
#include "include/effects/SkGradientShader.h"
#endif

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>

namespace XOS::UI {
namespace {

/**
 * @brief Construct a gradient spanning the projection of the view onto its gradient axis.
 * @param bounds Current logical size and origin.
 * @param decoration Gradient parameters and cache to update.
 */
void UpdateGradient(const SkRect& bounds, Detail::ViewDecoration& decoration) {
    const auto size = SkSize::Make(bounds.width(), bounds.height());
    if (size == decoration.gradient_size_ && decoration.gradient_shader_) {
        return;
    }
    const auto    radians = *decoration.gradient_angle_ * (std::numbers::pi_v<float> / 180);
    const auto    x       = std::cos(radians);
    const auto    y       = std::sin(radians);
    const auto    span    = (std::abs(x) * bounds.width() + std::abs(y) * bounds.height()) / 2;
    const SkPoint stops[]{
        {bounds.centerX() - x * span, bounds.centerY() - y * span},
        {bounds.centerX() + x * span, bounds.centerY() + y * span},
    };
#if __has_include("include/effects/SkGradient.h")
    const SkColor4f colors[]{
        SkColor4f::FromColor(decoration.gradient_colors_[0]),
        SkColor4f::FromColor(decoration.gradient_colors_[1])};
    const SkGradient gradient(SkGradient::Colors(colors, SkTileMode::kClamp), {});
    decoration.gradient_shader_ = SkShaders::LinearGradient(stops, gradient);
#else
    decoration.gradient_shader_ = SkGradientShader::MakeLinear(
        stops, decoration.gradient_colors_.data(), nullptr, 2, SkTileMode::kClamp);
#endif
    decoration.gradient_size_ = size;
}

}

/**
 * @brief Allocate drawing state only for views with optional appearance properties.
 * @return Writable decoration data for this view.
 */
Detail::ViewDecoration& Element::EnsureDecoration() {
    if (!decoration_) {
        decoration_ = std::make_unique<Detail::ViewDecoration>();
    }
    return *decoration_;
}

/**
 * @brief Store gradient parameters independently of the current layout constraints.
 * @param degrees Finite angle measured from the positive horizontal axis.
 * @param start Color at the start of the gradient.
 * @param end Color at the end of the gradient.
 * @return True when installed.
 */
bool Element::SetBackgroundGradient(float degrees, SkColor start, SkColor end) {
    if (!std::isfinite(degrees)) {
        return false;
    }
    auto&            decoration = EnsureDecoration();
    const auto       angle      = std::fmod(degrees, 360.f);
    const std::array colors{start, end};
    if (decoration.gradient_angle_ != angle || decoration.gradient_colors_ != colors) {
        decoration.gradient_angle_  = angle;
        decoration.gradient_colors_ = colors;
        decoration.gradient_shader_.reset();
        Invalidate();
    }
    return true;
}

/**
 * @brief Restore solid fill without affecting a configured outline.
 */
void Element::ClearBackgroundGradient() noexcept {
    if (HasBackgroundGradient()) {
        decoration_->gradient_angle_.reset();
        decoration_->gradient_shader_.reset();
        Invalidate();
    }
}

/**
 * @brief Validate and store the logical thickness and color for an inside stroke.
 * @param width Nonnegative border thickness in logical pixels.
 * @param color Border color.
 * @return True for a finite nonnegative thickness.
 */
bool Element::SetBorder(float width, SkColor color) {
    if (!std::isfinite(width) || width < 0) {
        return false;
    }
    auto& decoration = EnsureDecoration();
    if (decoration.border_width_ != width || decoration.border_color_ != color) {
        decoration.border_width_ = width;
        decoration.border_color_ = color;
        Invalidate();
    }
    return true;
}

/**
 * @brief Set a common rounding radius without requiring new layout.
 * @param radius Finite nonnegative logical radius.
 * @return True if the radius was accepted.
 */
bool Element::SetCornerRadius(float radius) noexcept {
    if (!std::isfinite(radius) || radius < 0) {
        return false;
    }
    if (corner_radius_ != radius) {
        corner_radius_ = radius;
        Invalidate();
    }
    return true;
}

/**
 * @brief Read the shared surface radius for controls painting a custom background.
 * @return Logical radius.
 */
float Element::GetCornerRadius() const noexcept {
    return corner_radius_;
}

/**
 * @brief Clip painting and hit testing to the same rounded surface when enabled.
 * @param clip True to use the rounded outline.
 */
void Element::SetClipToOutline(bool clip) noexcept {
    if (clip_to_outline_ != clip) {
        clip_to_outline_ = clip;
        Invalidate();
    }
}

/**
 * @brief Store a shadow while reusing an existing blur mask at the same radius.
 * @param offset Horizontal and vertical logical displacement.
 * @param sigma Blur standard deviation in logical pixels.
 * @param color Shadow color. Alpha zero disables the shadow.
 * @return True when the requested values were accepted.
 */
bool Element::SetShadow(SkPoint offset, float sigma, SkColor color) {
    if (!offset.isFinite() || !std::isfinite(sigma) || sigma < 0 || sigma > 128) {
        return false;
    }
    if (!decoration_ && SkColorGetA(color) == 0) {
        return true;
    }
    auto& decoration = EnsureDecoration();
    if (decoration.shadow_offset_ == offset && decoration.shadow_sigma_ == sigma &&
        decoration.shadow_color_ == color) {
        return true;
    }
    if ((SkColorGetA(decoration.shadow_color_) == 0) != (SkColorGetA(color) == 0)) {
        InvalidateParentSpatialIndex();
    }
    if (SkColorGetA(color) == 0 || sigma == 0) {
        decoration.shadow_filter_.reset();
    } else if (!decoration.shadow_filter_ || decoration.shadow_sigma_ != sigma) {
        decoration.shadow_filter_ = SkMaskFilter::MakeBlur(kNormal_SkBlurStyle, sigma);
    }
    decoration.shadow_offset_ = offset;
    decoration.shadow_sigma_  = sigma;
    decoration.shadow_color_  = color;
    Invalidate();
    return true;
}

/**
 * @brief Check the current content bounds and any circular corner cutouts.
 * @param point Element-local logical position.
 * @return True when the view contains the position.
 */
bool Element::ContainsLocalPoint(SkPoint point) const noexcept {
    const auto bounds = SkRect::MakeWH(bounds_.width(), bounds_.height());
    if (!bounds.contains(point.x(), point.y())) {
        return false;
    }
    if (!clip_to_outline_ || corner_radius_ <= 0) {
        return true;
    }
    const auto radius = std::min({corner_radius_, bounds.centerX(), bounds.centerY()});
    const auto dx     = std::abs(point.x() - bounds.centerX()) - bounds.centerX() + radius;
    const auto dy     = std::abs(point.y() - bounds.centerY()) - bounds.centerY() + radius;
    return dx <= 0 || dy <= 0 || dx * dx + dy * dy <= radius * radius;
}

/**
 * @brief Tell custom controls whether the base view will already draw a gradient background.
 * @return True when a gradient is configured.
 */
bool Element::HasBackgroundGradient() const noexcept {
    return decoration_ && decoration_->gradient_angle_.has_value();
}

/**
 * @brief Read the configured decoration border as the default skin.
 * @return Border width and color, or an empty style.
 */
Detail::PaintBorderStyle Element::GetPaintBorder() const noexcept {
    return decoration_
               ? Detail::PaintBorderStyle{decoration_->border_width_, decoration_->border_color_}
               : Detail::PaintBorderStyle{};
}

/**
 * @brief Draw a solid or cached gradient fill inside the view's current clip.
 * @param canvas Borrowed view-local canvas.
 * @param bounds Logical fill rectangle.
 */
void Element::PaintBackground(SkCanvas& canvas, const SkRect& bounds) {
    const auto stateColor = GetStateBackground();
    const auto color = stateColor.value_or(background_);
    const bool gradient = !stateColor && HasBackgroundGradient();
    if (!gradient && SkColorGetA(color) == 0) {
        return;
    }
    SkPaint paint;
    if (gradient) {
        UpdateGradient(bounds, *decoration_);
        paint.setShader(decoration_->gradient_shader_);
    }
    if (!paint.getShader()) {
        if (SkColorGetA(color) == 0) {
            return;
        }
        paint.setColor(color);
    }
    if (corner_radius_ > 0) {
        paint.setAntiAlias(true);
        canvas.drawRoundRect(bounds, corner_radius_, corner_radius_, paint);
    } else {
        canvas.drawRect(bounds, paint);
    }
}

/**
 * @brief Fill an opaque field by painting the inset background over the resolved outline.
 * @param canvas Borrowed view-local canvas.
 * @param bounds Outside shape in logical pixels.
 * @param border Active border appearance.
 * @return True when both fills could be combined without changing alpha.
 */
bool Element::PaintFramedBackground(
    SkCanvas&                       canvas,
    const SkRect&                   bounds,
    const Detail::PaintBorderStyle& border) const {
    const auto stateColor = GetStateBackground();
    const auto color = stateColor.value_or(background_);
    if (border.width_ <= 0 || SkColorGetA(border.color_) != SK_AlphaOPAQUE ||
        SkColorGetA(color) != SK_AlphaOPAQUE || (!stateColor && HasBackgroundGradient())) {
        return false;
    }
    const auto outer = SkRRect::MakeRectXY(bounds, corner_radius_, corner_radius_);
    auto       inner = outer;
    inner.inset(border.width_, border.width_);
    SkPaint paint;
    paint.setAntiAlias(corner_radius_ > 0);
    paint.setColor(border.color_);
    canvas.drawRRect(outer, paint);
    if (!inner.isEmpty()) {
        paint.setColor(color);
        canvas.drawRRect(inner, paint);
    }
    return true;
}

/**
 * @brief Paint the outline as a filled outer shape with its inner area removed.
 * @param canvas Borrowed view-local canvas.
 * @param bounds Logical outside rectangle.
 * @param border Active stroke properties.
 */
void Element::PaintBorder(
    SkCanvas&                       canvas,
    const SkRect&                   bounds,
    const Detail::PaintBorderStyle& border) const {
    const auto width = border.width_;
    const auto color = border.color_;
    if (width <= 0 || SkColorGetA(color) == 0) {
        return;
    }
    auto outer = SkRRect::MakeRectXY(bounds, corner_radius_, corner_radius_);
    auto inner = outer;
    inner.inset(width, width);
    SkPaint paint;
    paint.setAntiAlias(corner_radius_ > 0);
    paint.setColor(color);
    if (inner.isEmpty()) {
        canvas.drawRRect(outer, paint);
    } else {
        canvas.drawDRRect(outer, inner, paint);
    }
}

/**
 * @brief Include the blur's conservative support when rejecting off-clip shadows.
 * @param canvas Borrowed canvas with the parent clip active.
 * @param bounds Element bounds in parent coordinates.
 * @return True when a visible shadow may intersect the parent clip.
 */
bool Element::CanPaintShadow(SkCanvas& canvas, const SkRect& bounds) const {
    if (SkColorGetA(decoration_->shadow_color_) == 0) {
        return false;
    }
    const auto extent = std::ceil(decoration_->shadow_sigma_ * 3) + 1;
    const auto shadow = bounds.makeOffset(decoration_->shadow_offset_).makeOutset(extent, extent);
    return !canvas.quickReject(shadow);
}

/**
 * @brief Paint the shadow behind the fill, excluding the original shape's interior.
 * @param canvas Element-local canvas before the view's own clipping.
 * @param bounds Local shape receiving the shadow.
 */
void Element::PaintShadow(SkCanvas& canvas, const SkRect& bounds) const {
    if (SkColorGetA(decoration_->shadow_color_) == 0) {
        return;
    }
    SkAutoCanvasRestore restore(&canvas, true);
    const auto          outline = SkRRect::MakeRectXY(bounds, corner_radius_, corner_radius_);
    canvas.clipRRect(outline, SkClipOp::kDifference, true);
    SkPaint paint;
    paint.setAntiAlias(true);
    paint.setColor(decoration_->shadow_color_);
    paint.setMaskFilter(decoration_->shadow_filter_);
    const auto offset = decoration_->shadow_offset_;
    canvas.drawRRect(outline.makeOffset(offset.x(), offset.y()), paint);
}

}
