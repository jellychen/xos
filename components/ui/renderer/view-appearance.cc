/**
 * @file view-appearance.cc
 * @brief Implements common Skia backgrounds, rounded clips and inside borders.
 */

#include "../view/base/element.h"

#include "view-decoration.h"
#include "paint-border-style.h"
#include "paint-device-transform.h"

#include "include/core/SkBlurTypes.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkPaint.h"
#include "include/core/SkRRect.h"
#include "include/effects/SkImageFilters.h"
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
 * @brief Convert a physical thickness to local insets normal to each side of the outline.
 * @param canvas Current destination or logical tile recorder.
 * @param border Current border width and unit.
 * @return Logical insets for the left/right and top/bottom sides respectively.
 */
SkSize GetBorderInsets(const SkCanvas& canvas, const Detail::PaintBorderStyle& border) noexcept {
    if (!border.physical_) {
        return SkSize::Make(border.width_, border.width_);
    }
    const auto matrix  = Detail::PaintDeviceTransform::Get(canvas);
    const auto xLength = std::hypot(matrix.getScaleX(), matrix.getSkewY());
    const auto yLength = std::hypot(matrix.getSkewX(), matrix.getScaleY());

    /*
     * Divide by the projected scale perpendicular to each side, including affine shear.
     */
    const auto area =
        std::abs(matrix.getScaleX() * matrix.getScaleY() - matrix.getSkewX() * matrix.getSkewY());
    return area > 0 ? SkSize::Make(border.width_ * yLength / area, border.width_ * xLength / area)
                    : SkSize::Make(0, 0);
}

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
    if (decoration.unit_shader_) {
        decoration.gradient_shader_ = decoration.unit_shader_->makeWithLocalMatrix(
            SkMatrix::Scale(size.width(), size.height()));
        decoration.gradient_size_ = size;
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
        decoration.unit_shader_.reset();
        decoration.fills_.clear();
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
        decoration_->unit_shader_.reset();
        decoration_->fills_.clear();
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
    return SetBorderWidth(width, color, false);
}

/**
 * @brief Keep an inside border at the requested physical pixel width.
 * @param pixels Nonnegative physical stroke thickness.
 * @param color sRGB border color.
 * @return True for a finite nonnegative thickness.
 */
bool Element::SetPhysicalBorder(float pixels, SkColor color) {
    return SetBorderWidth(pixels, color, true);
}

/**
 * @brief Update the shared inside border only when its visible style changes.
 * @param width Stroke thickness in the selected unit.
 * @param color sRGB stroke color.
 * @param physical True to specify device pixels.
 * @return True when the width is valid.
 */
bool Element::SetBorderWidth(float width, SkColor color, bool physical) {
    if (!std::isfinite(width) || width < 0) {
        return false;
    }
    auto& decoration = EnsureDecoration();
    if (decoration.border_width_ != width || decoration.border_color_ != color ||
        decoration.border_physical_ != physical) {
        decoration.border_width_    = width;
        decoration.border_color_    = color;
        decoration.border_physical_ = physical;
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
    if (corner_radius_ != radius || (decoration_ && decoration_->corner_radii_)) {
        if (decoration_) {
            decoration_->corner_radii_.reset();
        }
        corner_radius_ = radius;
        Invalidate();
    }
    return true;
}

/**
 * @brief Store unequal corner radii without increasing the default element footprint.
 * @param radii Four logical radii in clockwise order from top left.
 * @return True when the radii are finite and nonnegative.
 */
bool Element::SetCornerRadii(const std::array<float, 4>& radii) {
    if (std::ranges::all_of(radii, [&](float radius) { return radius == radii.front(); })) {
        return SetCornerRadius(radii.front());
    }
    if (!std::ranges::all_of(
            radii, [](float radius) { return std::isfinite(radius) && radius >= 0; })) {
        return false;
    }
    auto& decoration = EnsureDecoration();
    if (decoration.corner_radii_ != radii) {
        decoration.corner_radii_ = radii;
        corner_radius_           = 0;
        Invalidate();
    }
    return true;
}

/**
 * @brief Resolve corner geometry using Skia's normalization for small rectangles.
 * @param bounds Outer logical rectangle.
 * @return Normalized outline.
 */
SkRRect Element::GetPaintOutline(const SkRect& bounds) const noexcept {
    if (!decoration_ || !decoration_->corner_radii_) {
        return SkRRect::MakeRectXY(bounds, corner_radius_, corner_radius_);
    }
    std::array<SkVector, 4> fitted;
    std::ranges::transform(*decoration_->corner_radii_, fitted.begin(), [](float radius) {
        return SkVector::Make(radius, radius);
    });
    SkRRect outline;
    outline.setRectRadii(bounds, fitted.data());
    return outline;
}

/**
 * @brief Identify either form of rounded outline without constructing Skia geometry.
 * @return True when any corner radius is nonzero.
 */
bool Element::HasRoundedOutline() const noexcept {
    return corner_radius_ > 0 || (decoration_ && decoration_->corner_radii_.has_value());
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
 * @brief Clip content and pointer hits to a path in local logical coordinates.
 * @param path File path or resource identifier.
 * @return True if the change to clip path was accepted.
 */
bool Element::SetClipPath(const SkPath& path) {
    if (!path.isFinite()) {
        return false;
    }
    auto& style = EnsureDecoration();
    if (!style.clip_path_) {
        style.clip_path_ = std::make_unique<SkPath>(path);
    } else if (*style.clip_path_ == path) {
        return true;
    } else {
        *style.clip_path_ = path;
    }
    Invalidate();
    return true;
}

/**
 * @brief Remove the custom clipping geometry from subsequent paints.
 */
void Element::ClearClipPath() noexcept {
    if (decoration_ && decoration_->clip_path_) {
        decoration_->clip_path_.reset();
        Invalidate();
    }
}

/**
 * @brief Mask the composed subtree with local shader alpha. Null clears the visual mask.
 * @param mask Mask for alpha mask.
 */
void Element::SetAlphaMask(sk_sp<SkShader> mask) {
    if (!decoration_ && !mask) {
        return;
    }
    auto& style = EnsureDecoration();
    if (!style.mask_paint_ && mask == style.alpha_mask_) {
        return;
    }
    style.mask_paint_.reset();
    style.alpha_mask_ = std::move(mask);
    Invalidate();
}

/**
 * @brief Apply a bounded Gaussian blur to the content group, including its children.
 * @param sigma Sigma for layer blur.
 * @return True if the change to layer blur was accepted.
 */
bool Element::SetLayerBlur(float sigma) {
    if (!(sigma >= 0 && sigma <= 64)) {
        return false;
    }
    if (GetLayerBlur() == sigma) {
        return true;
    }
    auto filter =
        sigma > 0 ? SkImageFilters::Blur(sigma, sigma, SkTileMode::kDecal, nullptr) : nullptr;
    if (sigma > 0 && !filter) {
        return false;
    }
    auto& style         = EnsureDecoration();
    style.layer_filter_ = std::move(filter);
    style.layer_sigma_  = sigma;
    Invalidate();
    return true;
}

/**
 * @brief Read the layer blur.
 * @return The current layer blur.
 */
float Element::GetLayerBlur() const noexcept {
    return decoration_ ? decoration_->layer_sigma_ : 0;
}

/**
 * @brief Apply a row-major 4x5 RGBA matrix to the whole group. Offsets use normalized channels.
 * @param matrix Matrix for layer color matrix.
 * @return True if the change to layer color matrix was accepted.
 */
bool Element::SetLayerColorMatrix(const std::array<float, 20>& matrix) {
    static constexpr std::array<float, 20> identity{1, 0, 0, 0, 0, 0, 1, 0, 0, 0,
                                                    0, 0, 1, 0, 0, 0, 0, 0, 1, 0};
    if (matrix == identity) {
        ClearLayerColorMatrix();
        return true;
    }
    if (decoration_ && decoration_->layer_color_ && decoration_->layer_color_->values_ == matrix) {
        return true;
    }
    if (!std::ranges::all_of(matrix, [](float value) { return std::isfinite(value); })) {
        return false;
    }
    auto filter = SkColorFilters::Matrix(matrix.data());
    if (!filter) {
        return false;
    }
    auto& cached = EnsureDecoration().layer_color_;
    if (!cached) {
        cached = std::make_unique<Detail::LayerColorMatrix>();
    }
    cached->values_ = matrix;
    cached->filter_ = std::move(filter);
    Invalidate();
    return true;
}

/**
 * @brief Remove the color transform applied to the composited layer.
 */
void Element::ClearLayerColorMatrix() noexcept {
    if (decoration_ && decoration_->layer_color_) {
        decoration_->layer_color_.reset();
        Invalidate();
    }
}

/**
 * @brief Composite the content group over its parent. Defaults to source-over.
 * @param mode Mode for layer blend mode.
 * @return True if the change to layer blend mode was accepted.
 */
bool Element::SetLayerBlendMode(SkBlendMode mode) {
    if (static_cast<unsigned>(mode) > static_cast<unsigned>(SkBlendMode::kLastMode)) {
        return false;
    }
    if ((decoration_ ? decoration_->layer_blend_ : SkBlendMode::kSrcOver) != mode) {
        const bool previous             = NeedsParentBackdrop();
        EnsureDecoration().layer_blend_ = mode;
        if (parent_ && previous != NeedsParentBackdrop()) {
            parent_->RefreshBackdropInSubtree();
        }
        Invalidate();
    }
    return true;
}

/**
 * @brief Store a shadow while reusing an existing blur mask at the same radius.
 * @param offset Horizontal and vertical logical displacement.
 * @param sigma Blur standard deviation in logical pixels.
 * @param color Shadow color. Alpha zero disables the shadow.
 * @return True when the requested values were accepted.
 */
bool Element::SetShadow(SkPoint offset, float sigma, SkColor color) {
    const BoxShadow shadow{.offset_ = offset, .blur_radius_ = sigma * 2, .color_ = color};
    return SetBoxShadows(std::span(&shadow, 1));
}

/**
 * @brief Replace the visible shadow stack and reuse compatible blur filters.
 * @param shadows Borrowed shadow specifications, with the topmost shadow first.
 * @return True if every specification was valid and installed.
 */
bool Element::SetBoxShadows(std::span<const BoxShadow> shadows) {
    if (std::ranges::any_of(shadows, [](const BoxShadow& shadow) {
            return !shadow.offset_.isFinite() || !std::isfinite(shadow.blur_radius_) ||
                   shadow.blur_radius_ < 0 || shadow.blur_radius_ > 256 ||
                   !std::isfinite(shadow.spread_);
        })) {
        return false;
    }
    const auto visible = [](const BoxShadow& shadow) { return SkColorGetA(shadow.color_) != 0; };
    if (!decoration_ && std::ranges::none_of(shadows, visible)) {
        return true;
    }
    auto& decoration = EnsureDecoration();
    if (std::ranges::equal(decoration.shadows_, shadows, {}, &Detail::BoxShadowPaint::style_)) {
        return true;
    }

    const auto                          previousBounds = GetOuterPaintBounds(bounds_);
    std::vector<Detail::BoxShadowPaint> layers;
    layers.reserve(shadows.size());
    bool outer = false;
    bool inset = false;
    for (const auto& shadow : shadows) {
        if (!visible(shadow)) {
            continue;
        }
        auto& layer                     = layers.emplace_back(shadow, nullptr);
        (shadow.inset_ ? inset : outer) = true;
        if (shadow.blur_radius_ > 0) {
            /*
             * Reuse filters across layers and appearance changes at the same blur radius.
             */
            const auto match = std::ranges::find(
                decoration.shadows_, shadow.blur_radius_, [](const Detail::BoxShadowPaint& cached) {
                    return cached.style_.blur_radius_;
                });
            layer.filter_ =
                match != decoration.shadows_.end()
                    ? match->filter_
                    : SkMaskFilter::MakeBlur(kNormal_SkBlurStyle, shadow.blur_radius_ / 2);
        }
    }
    decoration.shadows_           = std::move(layers);
    decoration.has_outer_shadows_ = outer;
    decoration.has_inset_shadows_ = inset;
    if (previousBounds != GetOuterPaintBounds(bounds_)) {
        InvalidateParentSpatialIndex();
    }
    Invalidate();
    return true;
}

/**
 * @brief Configure and retain the filter while invalidating any enclosing tile recordings.
 * @param sigma Gaussian standard deviation in logical pixels from zero to 64.
 * @return True when the radius is supported.
 */
bool Element::SetBackdropBlur(float sigma) {
    if (!std::isfinite(sigma) || sigma < 0 || sigma > 64) {
        return false;
    }
    if ((decoration_ ? decoration_->backdrop_sigma_ : 0) == sigma) {
        return true;
    }
    auto& decoration = EnsureDecoration();
    decoration.backdrop_filter_ =
        sigma > 0 ? SkImageFilters::Blur(sigma, sigma, SkTileMode::kClamp, nullptr) : nullptr;
    decoration.backdrop_sigma_ = sigma;
    RefreshBackdropInSubtree();
    Invalidate();
    return true;
}

/**
 * @brief Read the configured backdrop blur without allocating decoration.
 * @return Logical standard deviation, or zero when disabled.
 */
float Element::GetBackdropBlur() const noexcept {
    return decoration_ ? decoration_->backdrop_sigma_ : 0;
}

/**
 * @brief Layer blending and outline strokes run outside the view's own tile replay.
 * Only an enclosing transparent tile would replace the required destination.
 * @return True when rendering depends on the parent surface.
 */
bool Element::NeedsParentBackdrop() const noexcept {
    return subtree_has_backdrop_ ||
           (decoration_ && (decoration_->layer_blend_ != SkBlendMode::kSrcOver ||
                            decoration_->has_blended_stroke_));
}

/**
 * @brief Propagate whether isolated tile replay would lose pixels needed by a backdrop.
 */
void Element::RefreshBackdropInSubtree() noexcept {
    for (auto* element = this; element; element = element->parent_) {
        const bool needsBackdrop =
            (element->decoration_ && element->decoration_->backdrop_filter_) ||
            std::ranges::any_of(element->ReadChildren(), [](const auto& child) {
                return child->NeedsParentBackdrop() && child->IsPresented();
            });
        if (element->subtree_has_backdrop_ == needsBackdrop) {
            break;
        }
        element->subtree_has_backdrop_ = needsBackdrop;
    }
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
    if (decoration_ && decoration_->clip_path_ &&
        !decoration_->clip_path_->contains(point.x(), point.y())) {
        return false;
    }
    if (!clip_to_outline_ || !HasRoundedOutline()) {
        return true;
    }
    if (decoration_ && decoration_->corner_radii_) {
        const auto outline = GetPaintOutline(bounds);
        for (std::size_t index = 0; index < 4; ++index) {
            const auto radius = outline.radii(static_cast<SkRRect::Corner>(index));
            const auto dx =
                radius.x() - (index == 0 || index == 3 ? point.x() : bounds.right() - point.x());
            const auto dy = radius.y() - (index < 2 ? point.y() : bounds.bottom() - point.y());
            if (dx > 0 && dy > 0) {
                const auto x = dx / radius.x();
                const auto y = dy / radius.y();
                return x * x + y * y <= 1;
            }
        }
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
    return decoration_ && (decoration_->gradient_angle_ || decoration_->unit_shader_);
}

/**
 * @brief Supply the normal solid background for a state transition.
 * @return Base color, or empty for a gradient.
 */
std::optional<SkColor> Element::GetBaseTransitionFill() const noexcept {
    return HasBackgroundGradient() ? std::nullopt : std::optional(background_);
}

/**
 * @brief Read the configured decoration border as the default skin.
 * @return Border width and color, or an empty style.
 */
Detail::PaintBorderStyle Element::GetPaintBorder() const noexcept {
    return decoration_
               ? Detail::PaintBorderStyle{.width_ = decoration_->border_width_,
                                          .color_ = decoration_->border_color_,
                                          .physical_ = decoration_->border_physical_}
               : Detail::PaintBorderStyle{};
}

/**
 * @brief Draw a solid or cached gradient fill inside the view's current clip.
 * @param canvas Borrowed view-local canvas.
 * @param bounds Logical fill rectangle.
 */
void Element::PaintBackground(SkCanvas& canvas, const SkRect& bounds) {
    const auto stateColor = GetStateBackground();
    const auto color      = stateColor.value_or(background_);
    const bool gradient   = !stateColor && HasBackgroundGradient();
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
    if (HasRoundedOutline()) {
        paint.setAntiAlias(true);
        canvas.drawRRect(GetPaintOutline(bounds), paint);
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
    const auto color      = stateColor.value_or(background_);
    if (border.width_ <= 0 || SkColorGetA(border.color_) != SK_AlphaOPAQUE ||
        SkColorGetA(color) != SK_AlphaOPAQUE || (!stateColor && HasBackgroundGradient())) {
        return false;
    }
    const auto outer = GetPaintOutline(bounds);
    auto       inner = outer;
    const auto inset = GetBorderInsets(canvas, border);
    inner.inset(inset.width(), inset.height());
    SkPaint paint;
    paint.setAntiAlias(!outer.isRect());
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
    const auto outer = GetPaintOutline(bounds);
    auto       inner = outer;
    const auto inset = GetBorderInsets(canvas, border);
    inner.inset(inset.width(), inset.height());
    SkPaint paint;
    paint.setAntiAlias(!outer.isRect());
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
bool Element::CanPaintOutside(SkCanvas& canvas, const SkRect& bounds) const {
    const auto shadow = GetOuterPaintBounds(bounds);
    return !shadow.isEmpty() && !canvas.quickReject(shadow);
}

/**
 * @brief Bound the visible outer shadows conservatively for culling and opacity layers.
 * @param bounds Border box before applying offsets and spread.
 * @return Combined effect bounds, or an empty rectangle when nothing extends outward.
 */
SkRect Element::GetOuterPaintBounds(const SkRect& bounds) const noexcept {
    auto coverage = SkRect::MakeEmpty();
    if (decoration_ && decoration_->stroke_outset_ > 0) {
        const auto width = decoration_->stroke_outset_;
        coverage         = bounds.makeOutset(width, width);
    }
    if (decoration_ && decoration_->has_outer_shadows_) {
        for (const auto& layer : decoration_->shadows_) {
            const auto& shadow = layer.style_;
            if (shadow.inset_) {
                continue;
            }
            auto shape = bounds.makeOutset(shadow.spread_, shadow.spread_);
            if (!shape.isEmpty()) {
                const auto blur = std::ceil(shadow.blur_radius_ * 1.5f) + 1;
                shape.offset(shadow.offset_);
                coverage.join(shape.makeOutset(blur, blur));
            }
        }
    }
    return coverage;
}

/**
 * @brief Paint outer shadows with their original shape's interior excluded.
 * @param canvas Element-local canvas before the element's own clipping.
 * @param bounds Local shape receiving the shadows.
 */
void Element::PaintShadow(SkCanvas& canvas, const SkRect& bounds) const {
    const auto          outline = GetPaintOutline(bounds);
    SkAutoCanvasRestore restore(&canvas, true);
    canvas.clipRRect(outline, SkClipOp::kDifference, true);
    for (auto layer = decoration_->shadows_.rbegin(); layer != decoration_->shadows_.rend();
         ++layer) {
        const auto& shadow = layer->style_;
        if (shadow.inset_) {
            continue;
        }
        auto shape = outline.makeOffset(shadow.offset_.x(), shadow.offset_.y());
        shape.outset(shadow.spread_, shadow.spread_);
        SkPaint paint;
        paint.setAntiAlias(true);
        paint.setColor(shadow.color_);
        paint.setMaskFilter(layer->filter_);
        canvas.drawRRect(shape, paint);
    }
}

/**
 * @brief Paint a blurred ring inside the outline by offsetting and shrinking its inner hole.
 * @param canvas Element-local canvas already clipped to the border box.
 * @param bounds Local shape receiving the inset shadows.
 */
void Element::PaintInsetShadows(SkCanvas& canvas, const SkRect& bounds) const {
    const auto          outline = GetPaintOutline(bounds);
    SkAutoCanvasRestore restore(&canvas, true);
    if (!outline.isRect()) {
        canvas.clipRRect(outline, true);
    }
    for (auto layer = decoration_->shadows_.rbegin(); layer != decoration_->shadows_.rend();
         ++layer) {
        const auto& shadow = layer->style_;
        if (!shadow.inset_) {
            continue;
        }
        auto hole = outline.makeOffset(shadow.offset_.x(), shadow.offset_.y());
        hole.inset(shadow.spread_, shadow.spread_);
        auto surround = bounds;
        surround.join(hole.rect());
        const auto blur = std::ceil(shadow.blur_radius_ * 1.5f) + 1;
        surround.outset(blur, blur);
        SkPaint paint;
        paint.setAntiAlias(true);
        paint.setColor(shadow.color_);
        paint.setMaskFilter(layer->filter_);
        if (hole.isEmpty()) {
            canvas.drawRect(surround, paint);
        } else {
            canvas.drawDRRect(SkRRect::MakeRect(surround), hole, paint);
        }
    }
}

/**
 * @brief Let Skia sample the active destination and composite the blur inside the outline.
 * @param canvas Element-local destination holding previously drawn pixels.
 * @param bounds Local bounds of the element.
 * @param opacity Strength of the filtered backdrop.
 */
void Element::PaintBackdrop(SkCanvas& canvas, const SkRect& bounds, float opacity) const {
    const auto stateColor = GetStateBackground();
    if ((stateColor || !HasBackgroundGradient()) &&
        SkColorGetA(stateColor.value_or(background_)) == SK_AlphaOPAQUE && opacity == 1) {
        return;
    }
    SkAutoCanvasRestore restore(&canvas, true);
    if (HasRoundedOutline()) {
        canvas.clipRRect(GetPaintOutline(bounds), true);
    } else {
        canvas.clipRect(bounds);
    }
    if (canvas.isClipEmpty()) {
        return;
    }
    SkPaint composite;
    composite.setAlphaf(opacity);

    /*
     * Backdrop filtering keeps the source on its current Skia raster or GPU surface.
     */
    canvas.saveLayer(
        SkCanvas::SaveLayerRec(&bounds, &composite, decoration_->backdrop_filter_.get(), 0));
}

}
