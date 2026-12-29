/**
 * @file background-fill.cc
 * @brief Compile a fill stack once in unit space, independently of layout and display scale.
 */

#include "../view/base/element.h"
#include "view-decoration.h"

#include "include/core/SkColorSpace.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkRRect.h"
#include "include/effects/SkDashPathEffect.h"
#include "include/effects/SkRuntimeEffect.h"
#if __has_include("include/effects/SkGradient.h")
#include "include/effects/SkGradient.h"
#else
#include "include/effects/SkGradientShader.h"
#endif

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>

namespace XOS::UI {
namespace {
using Kind = BackgroundFill::Kind;

/**
 * @brief A lookup texture can interpolate across a hard stop. For short transitions
 * evaluate the original stops in float on both raster and Ganesh. Keep the
 * shader source independent of user colors and compile each size only once.
 * @param kind Kind.
 * @param basis Basis.
 * @param colors Colors.
 * @param positions Positions.
 * @param count Number of entries in the range.
 * @return Shader for the narrow color transition.
 */
template <int N>
sk_sp<SkShader> NarrowRamp(
    Kind             kind,
    const SkMatrix&  basis,
    const SkColor4f* colors,
    const float*     positions,
    int              count) {
    static const auto effect = SkRuntimeEffect::MakeForShader(SkStringPrintf(
                                                                  R"(
        layout(color) uniform float4 colors[%d];
        uniform float positions[%d];
        uniform float shape;
        half4 main(float2 p) {
            float t = p.x;
            if (shape == 1) t = length(p);
            if (shape == 2 && (p.x != 0 || p.y != 0)) {
                t = atan(p.y, p.x) * 0.159154943091895;
                if (t < 0) t += 1;
            }
            if (shape == 3) t = abs(p.x) + abs(p.y);
            float4 color = colors[0];
            for (int i = 1; i < %d; ++i) {
                float a = positions[i - 1], b = positions[i];
                if (t >= b) {
                    color = colors[i];
                } else if (t > a) {
                    color = mix(colors[i - 1], colors[i], (t - a) / (b - a));
                }
            }
            return half4(color.rgb * color.a, color.a);
        }
    )",
                                                                  N,
                                                                  N,
                                                                  N))
                                   .effect;
    if (!effect) {
        return nullptr;
    }
    std::array<SkColor4f, N> rgba;
    std::array<float, N>     offsets;
    for (int i = 0; i < N; ++i) {
        const int stop = std::min(i, count - 1);
        rgba[i]        = colors[stop];
        offsets[i]     = positions[stop];
    }
    SkRuntimeShaderBuilder builder(effect);
    builder.uniform("colors")    = rgba;
    builder.uniform("positions") = offsets;
    builder.uniform("shape")     = kind == Kind::LINEAR    ? 0.f
                                   : kind == Kind::RADIAL  ? 1.f
                                   : kind == Kind::ANGULAR ? 2.f
                                                           : 3.f;
    return builder.makeShader(&basis);
}

/**
 * @brief Construct the paint source for a background layer.
 * @param fill Fill.
 * @return Shader for the resolved background paint.
 */
sk_sp<SkShader> MakeFill(const BackgroundFill& fill) {
    if (!(fill.opacity_ >= 0 && fill.opacity_ <= 1) ||
        static_cast<unsigned>(fill.blend_) > static_cast<unsigned>(SkBlendMode::kLastMode)) {
        return nullptr;
    }
    const auto color = [&](SkColor value) {
        auto c = SkColor4f::FromColor(value);
        c.fA *= fill.opacity_;
        return c;
    };
    if (fill.kind_ == Kind::SOLID) {
        return SkShaders::Color(color(fill.color_), nullptr);
    }
    if (fill.kind_ < Kind::LINEAR || fill.kind_ > Kind::DIAMOND || fill.stops_.empty() ||
        fill.stops_.size() > std::numeric_limits<int>::max()) {
        return nullptr;
    }

    /*
     * Some design exports retain a single stop after editing. This is a constant fill
     * even if the axis collapsed, so it does not need an invertible basis.
     */
    if (fill.stops_.size() == 1) {
        const auto& stop = fill.stops_.front();
        if (!(stop.position_ >= 0 && stop.position_ <= 1)) {
            return nullptr;
        }
        return SkShaders::Color(color(stop.color_), nullptr);
    }
    const auto x = fill.to_ - fill.from_;
    const auto y = fill.axis_ ? *fill.axis_ - fill.from_ : SkVector::Make(-x.y(), x.x());
    const auto basis =
        SkMatrix::MakeAll(x.x(), y.x(), fill.from_.x(), x.y(), y.y(), fill.from_.y(), 0, 0, 1);
    if (!basis.isFinite() || !basis.invert()) {
        return nullptr;
    }

    Common::SmallVector<SkColor4f, 8> colors;
    Common::SmallVector<float, 8>     positions;
    colors.reserve(fill.stops_.size());
    positions.reserve(fill.stops_.size());
    bool  narrow = false;
    float last   = 0;
    for (const auto& stop : fill.stops_) {
        if (!(stop.position_ >= last && stop.position_ <= 1)) {
            return nullptr;
        }
        narrow |= !positions.empty() && stop.position_ - last < 0.005f;
        last = stop.position_;
        positions.push_back(last);
        colors.push_back(color(stop.color_));
    }

    if (narrow && colors.size() <= 32) {
        const int  size = static_cast<int>(colors.size());
        const auto make = size <= 4    ? NarrowRamp<4>
                          : size <= 8  ? NarrowRamp<8>
                          : size <= 16 ? NarrowRamp<16>
                                       : NarrowRamp<32>;
        if (auto exact = make(fill.kind_, basis, colors.data(), positions.data(), size)) {
            return exact;
        }
    }

    constexpr SkPoint endpoints[]{
        {0, 0},
        {1, 0}
    };
    sk_sp<SkShader> ramp;
#if __has_include("include/effects/SkGradient.h")
    const SkGradient gradient(
        SkGradient::Colors(
            {colors.data(), colors.size()},
            {positions.data(), positions.size()},
            SkTileMode::kClamp),
        {});
    if (fill.kind_ == Kind::RADIAL) {
        return SkShaders::RadialGradient({0, 0}, 1, gradient, &basis);
    }
    if (fill.kind_ == Kind::ANGULAR) {
        return SkShaders::SweepGradient({0, 0}, gradient, &basis);
    }
    ramp = SkShaders::LinearGradient(endpoints, gradient);
#else
    const int count = static_cast<int>(colors.size());
    if (fill.kind_ == Kind::RADIAL) {
        return SkGradientShader::MakeRadial(
            {0, 0},
            1,
            colors.data(),
            nullptr,
            positions.data(),
            count,
            SkTileMode::kClamp,
            0,
            &basis);
    }
    if (fill.kind_ == Kind::ANGULAR) {
        return SkGradientShader::MakeSweep(
            0, 0, colors.data(), nullptr, positions.data(), count, 0, &basis);
    }
    ramp = SkGradientShader::MakeLinear(
        endpoints, colors.data(), nullptr, positions.data(), count, SkTileMode::kClamp);
#endif
    if (!ramp) {
        return nullptr;
    }
    if (fill.kind_ == Kind::LINEAR) {
        return ramp->makeWithLocalMatrix(basis);
    }
    if (fill.kind_ != Kind::DIAMOND) {
        return nullptr;
    }

    /*
     * Keep Skia's stop interpolation and color handling. Only remap the distance.
     */
    static const auto diamond = SkRuntimeEffect::MakeForShader(SkString(R"(
        uniform shader ramp;
        half4 main(float2 p) { return ramp.eval(float2(abs(p.x) + abs(p.y), 0)); }
    )"))
                                    .effect;
    if (!diamond) {
        return nullptr;
    }
    SkRuntimeShaderBuilder builder(diamond);
    builder.child("ramp") = std::move(ramp);
    return builder.makeShader(&basis);
}
}

/**
 * @brief Fit a declarative alpha mask to the element on each size change.
 * @param fill Fill for alpha mask fill.
 * @return True if the change to alpha mask fill was accepted.
 */
bool Element::SetAlphaMaskFill(const BackgroundFill& fill) {
    if (decoration_ && decoration_->mask_paint_ && decoration_->mask_paint_->style_ == fill) {
        return true;
    }
    auto shader = MakeFill(fill);
    if (!shader) {
        return false;
    }
    auto& style       = EnsureDecoration();
    style.mask_paint_ = std::make_unique<Detail::MaskPaint>(fill, std::move(shader));
    style.alpha_mask_.reset();
    Invalidate();
    return true;
}

/**
 * @brief Replace fills, back to front. An invalid layer leaves the old background intact.
 * @param fills Fills for background fills.
 * @return True if the change to background fills was accepted.
 */
bool Element::SetBackgroundFills(std::span<const BackgroundFill> fills) {
    if (fills.empty()) {
        ClearBackgroundGradient();
        return true;
    }
    if (decoration_ && std::ranges::equal(decoration_->fills_, fills)) {
        return true;
    }
    sk_sp<SkShader> stack;
    for (const auto& layer : fills) {
        auto source = MakeFill(layer);
        if (!source) {
            return false;
        }
        stack = stack ? SkShaders::Blend(layer.blend_, std::move(stack), std::move(source))
                      : std::move(source);
        if (!stack) {
            return false;
        }
    }
    auto& style = EnsureDecoration();
    style.fills_.assign(fills.begin(), fills.end());
    style.gradient_angle_.reset();
    style.gradient_shader_.reset();
    style.unit_shader_ = std::move(stack);
    Invalidate();
    return true;
}

/**
 * @brief Set additional strokes, back to front. Pass an empty list to clear.
 * @param strokes Strokes for outline strokes.
 * @return True if the change to outline strokes was accepted.
 */
bool Element::SetOutlineStrokes(std::span<const OutlineStroke> strokes) {
    if (strokes.empty() && (!decoration_ || decoration_->strokes_.empty())) {
        return true;
    }
    if (decoration_ &&
        std::ranges::equal(decoration_->strokes_, strokes, {}, &Detail::StrokePaint::style_)) {
        return true;
    }

    std::vector<Detail::StrokePaint> layers;
    layers.reserve(strokes.size());
    bool  blended = false;
    float outset  = 0;
    for (const auto& stroke : strokes) {
        if (!(stroke.width_ > 0) || !std::isfinite(stroke.width_) ||
            !std::isfinite(stroke.phase_) || stroke.dashes_.size() % 2 ||
            stroke.align_ > OutlineStroke::Align::OUTSIDE) {
            return false;
        }
        auto& layer = layers.emplace_back();
        if (!stroke.dashes_.empty()) {
            float total = 0;
            for (float d : stroke.dashes_) {
                if (!(d > 0)) {
                    return false;
                }
                total += d;
            }
            if (!std::isfinite(total)) {
                return false;
            }
            auto effect = SkDashPathEffect::Make(
                {stroke.dashes_.data(), stroke.dashes_.size()}, stroke.phase_);
            if (!effect) {
                return false;
            }
            layer.paint_.setPathEffect(std::move(effect));
        }
        auto shader = MakeFill(stroke.paint_);
        if (!shader) {
            return false;
        }
        if (stroke.paint_.kind_ == Kind::SOLID) {
            layer.paint_.setShader(std::move(shader));
        } else {
            layer.unit_shader_ = std::move(shader);
        }
        layer.style_ = stroke;
        blended |= stroke.paint_.blend_ != SkBlendMode::kSrcOver;
        layer.paint_.setBlendMode(stroke.paint_.blend_);
        layer.paint_.setAntiAlias(true);
        layer.paint_.setStyle(SkPaint::kStroke_Style);
        layer.paint_.setStrokeWidth(stroke.width_);
        if (stroke.align_ != OutlineStroke::Align::INSIDE) {
            const float edge = stroke.align_ == OutlineStroke::Align::CENTER ? 0.5f : 1.f;
            outset           = std::max(outset, stroke.width_ * edge);
        }
    }
    auto& style = EnsureDecoration();
    if (style.stroke_outset_ != outset) {
        InvalidateParentSpatialIndex();
    }
    style.stroke_outset_      = outset;
    const bool previous       = NeedsParentBackdrop();
    style.strokes_            = std::move(layers);
    style.has_blended_stroke_ = blended;
    if (parent_ && previous != NeedsParentBackdrop()) {
        parent_->RefreshBackdropInSubtree();
    }
    Invalidate();
    return true;
}

/**
 * @brief Paint the configured outline stack above the content.
 * @param canvas Canvas borrowed for the drawing operation.
 * @param bounds Rectangle delimiting the operation.
 */
void Element::PaintOutlineStrokes(SkCanvas& canvas, const SkRect& bounds) {
    const auto outline = GetPaintOutline(bounds);
    const auto size    = SkSize::Make(bounds.width(), bounds.height());
    for (auto& layer : decoration_->strokes_) {
        const auto& stroke = layer.style_;
        if (layer.unit_shader_ && layer.size_ != size) {
            layer.paint_.setShader(layer.unit_shader_->makeWithLocalMatrix(
                SkMatrix::Scale(bounds.width(), bounds.height())));
            layer.size_ = size;
        }
        const float half  = stroke.width_ / 2;
        const float shift = stroke.align_ == OutlineStroke::Align::INSIDE    ? -half
                            : stroke.align_ == OutlineStroke::Align::OUTSIDE ? half
                                                                             : 0.f;
        auto        path  = outline;
        path.outset(shift, shift);
        if (path.isEmpty()) {
            auto paint = layer.paint_;
            paint.setStyle(SkPaint::kFill_Style);
            canvas.drawRRect(outline, paint);
        } else {
            canvas.drawRRect(path, layer.paint_);
        }
    }
}

}
