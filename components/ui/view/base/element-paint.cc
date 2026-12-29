/**
 * @file element-paint.cc
 * @brief Traverses and draws the element tree using Skia.
 */

#include "element.h"

#include "common/functional/scope-exit.h"
#include "../../renderer/canvas-layer.h"
#include "../../renderer/paint-device-transform.h"
#include "../../renderer/solid-rect.h"
#include "../../renderer/paint-border-style.h"
#include "../../renderer/view-decoration.h"

#include "include/core/SkCanvas.h"
#include "include/core/SkColorSpace.h"
#include "include/core/SkPaint.h"
#include "include/core/SkRRect.h"

#include <algorithm>
#include <cmath>
#include <typeinfo>

namespace XOS::UI {

/**
 * @brief Clip and paint this view, followed by children in front-to-back stacking order.
 * @param canvas Borrowed canvas in parent coordinates.
 */
void Element::Paint(SkCanvas& canvas) {
    const Detail::CanvasLayerBatch batch(canvas.recordingContext());
    PaintAt(canvas, SkPoint::Make(0, 0));
}

/**
 * @brief Identify a rectangular fill that does not depend on element clipping or custom drawing.
 * @return True for a plain leaf whose opacity and outline need no canvas state changes.
 */
bool Element::IsPlainFill() const noexcept {
    return !children_ && !decoration_ && !tile_cache_ && !state_styles_ && corner_radius_ == 0 &&
           typeid(*this) == typeid(Element) && !HasTransform();
}

/**
 * @brief Cull the subtree in parent coordinates and paint it in a single local transform.
 * @param canvas Borrowed canvas in parent coordinates.
 * @param offset Additional child translation, in logical pixels.
 * @param parentClip Optional conservative clip already resolved for this traversal.
 */
void Element::PaintAt(SkCanvas& canvas, SkPoint offset, const SkRect* parentClip) {
    if (!IsPresented() || bounds_.isEmpty()) {
        return;
    }
    const auto opacity = GetOpacity();
    if (opacity <= 0) {
        return;
    }
    const bool transformed = HasTransform();
    const auto positioned = transformed ? GetTransformedBounds(offset) : bounds_.makeOffset(offset);
    if (transformed && (!positioned.isFinite() || positioned.isEmpty())) {
        return;
    }
    if (IsPlainFill()) {
        /*
         * The fill is the entire rectangular clip and has no custom draw hooks.
         */
        if (SkColorGetA(background_) != 0) {
            SkPaint paint;
            paint.setColor(background_);
            if (opacity < 1) {
                paint.setAlphaf(paint.getAlphaf() * opacity);
            }
            canvas.drawRect(Detail::DevicePixelGrid::HardRect(canvas, positioned), paint);
        }
        return;
    }
    const bool outside =
        parentClip && !transformed && !decoration_
            ? !positioned.isFinite() || !SkRect::Intersects(*parentClip, positioned)
            : canvas.quickReject(positioned);
    if (outside && (!decoration_ || (!transformed && !CanPaintOutside(canvas, positioned)))) {
        return;
    }

    /*
     * Keep each child in the same coordinate space used by the hit tester.
     */
    SkAutoCanvasRestore restore(&canvas, true);
    if (transformed) {
        canvas.concat(GetParentTransform(offset));
    } else {
        canvas.translate(bounds_.left() + offset.x(), bounds_.top() + offset.y());
    }
    const auto local = SkRect::MakeWH(bounds_.width(), bounds_.height());
    if (decoration_ && decoration_->clip_path_) {
        canvas.clipPath(*decoration_->clip_path_, true);
        if (canvas.isClipEmpty()) {
            return;
        }
    }
    if (decoration_ && decoration_->mask_paint_) {
        auto&      mask = *decoration_->mask_paint_;
        const auto size = SkSize::Make(local.width(), local.height());
        if (mask.size_ != size) {
            decoration_->alpha_mask_ = mask.unit_shader_->makeWithLocalMatrix(
                SkMatrix::Scale(size.width(), size.height()));
            mask.size_ = size;
        }
    }
    if (decoration_ && decoration_->alpha_mask_) {
        canvas.clipShader(decoration_->alpha_mask_);
    }
    if (!outside && decoration_ && decoration_->backdrop_filter_) {
        PaintBackdrop(canvas, local, opacity);
    }
    const bool filtered = decoration_ && (decoration_->layer_filter_ || decoration_->layer_color_ ||
                                          decoration_->layer_blend_ != SkBlendMode::kSrcOver);
    if (opacity < 1 || filtered || (decoration_ && decoration_->alpha_mask_)) {
        auto layer = local;
        if (decoration_ && decoration_->HasOuterPaint()) {
            layer.join(GetOuterPaintBounds(local));
        }
        if (filtered) {
            /*
             * Keep filtered damage within the same spatial bounds as hit testing and tile replay.
             */
            canvas.clipRect(layer);
            SkPaint composite;
            composite.setAlphaf(opacity);
            composite.setImageFilter(decoration_->layer_filter_);
            if (decoration_->layer_color_) {
                composite.setColorFilter(decoration_->layer_color_->filter_);
            }
            composite.setBlendMode(decoration_->layer_blend_);
            canvas.saveLayer(&layer, &composite);
        } else {
            canvas.saveLayerAlphaf(&layer, opacity);
        }
    }
    if (!content_only_ && decoration_ && decoration_->has_outer_shadows_) {
        PaintShadow(canvas, local);
    }

    /*
     * Restore the content clip before painting centered and outside strokes.
     */
    const bool strokes = !content_only_ && decoration_ && !decoration_->strokes_.empty();
    {
        SkAutoCanvasRestore contentClip(&canvas, strokes);
        if (!tile_cache_ || subtree_has_backdrop_ || !PaintTiles(canvas, local)) {
            PaintContents(canvas, local);
        }
    }
    if (strokes) {
        PaintOutlineStrokes(canvas, local);
    }
}

/**
 * @brief Draw clipped backgrounds, content, descendants and border using local coordinates.
 * @param canvas Borrowed destination or tile recorder.
 * @param local Content bounds in logical pixels.
 * @param tiles Areas of the physical tiles that need content, in logical pixels.
 * @pre The caller owns a canvas save scope or is recording a standalone picture.
 */
void Element::PaintContents(SkCanvas& canvas, const SkRect& local, std::span<const SkRect> tiles) {
    const bool rounded = clip_to_outline_ && HasRoundedOutline();
    const auto clip    = Detail::DevicePixelGrid::HardRect(canvas, local);
    canvas.clipRect(clip);
    if (canvas.isClipEmpty()) {
        return;
    }
    if (content_only_ && !children_) {
        if (rounded) {
            canvas.clipRRect(GetPaintOutline(local), true);
        }
        OnDraw(canvas, local);
        return;
    }
    auto        border = GetPaintBorder();
    const auto& frame  = HasRoundedOutline() ? local : clip;
    border.color_ = GetPaintStateColor(&ElementStateStyle::border_color_).value_or(border.color_);
    const bool inset = decoration_ && decoration_->has_inset_shadows_;
    const bool framed =
        !inset && border.paint_with_background_ && PaintFramedBackground(canvas, frame, border);
    if (!framed && (SkColorGetA(background_) != 0 || decoration_ || state_styles_)) {
        PaintBackground(canvas, HasBackgroundGradient() ? local : frame);
    }
    if (inset) {
        PaintInsetShadows(canvas, local);
    }
    const bool paintBorder = !framed && border.width_ > 0;
    if (!children_ && !paintBorder) {
        /*
         * The caller already restores the canvas after this leaf's final draw.
         */
        if (rounded) {
            canvas.clipRRect(GetPaintOutline(local), true);
        }
        OnDraw(canvas, local);
        return;
    }

    const auto children = ReadStackedChildren();
    {
        SkAutoCanvasRestore restoreClip(&canvas, rounded);
        if (rounded) {
            canvas.clipRRect(GetPaintOutline(local), true);
        }
        {
            SkAutoCanvasRestore restoreContent(&canvas, true);
            OnDraw(canvas, local);
        }
        if (children && (children->size() < spatial_index_min_children_ ||
                         !PaintClippedChildren(canvas, *children, tiles))) {
            PaintChildren(canvas, *children);
        }
    }
    if (paintBorder) {
        PaintBorder(canvas, frame, border);
    }
}

/**
 * @brief Combine consecutive opaque child fills while keeping custom drawing in stacking order.
 * @param canvas Borrowed parent-local destination.
 * @param children Sibling paint order captured before custom drawing.
 */
void Element::PaintChildren(SkCanvas& canvas, std::span<const std::shared_ptr<Element>> children) {
    constexpr std::size_t kMinimumChildren = 16;
    const bool            batch            = [&] {
        if (children.size() < kMinimumChildren || !canvas.recordingContext() ||
            !canvas.isClipRect()) {
            return false;
        }
        const auto  info       = canvas.imageInfo();
        const auto* colorSpace = info.colorSpace();
        return (!colorSpace || colorSpace->isSRGB()) &&
               canvas.getLocalToDeviceAs3x3().isScaleTranslate();
    }();
    if (!batch) {
        for (const auto& child : children) {
            if (child->parent_ == this) {
                child->PaintAt(canvas, GetChildOffset(*child));
            }
        }
        return;
    }

    /*
     * The conservative logical clip can reject simple siblings without mapping each child
     * into device space. Their exact clips still belong to Skia.
     */
    const Detail::DevicePixelGrid grid(canvas);
    const auto                    clip       = canvas.getLocalClipBounds();
    const auto*                   parentClip = !clip.isEmpty() && clip.isFinite() ? &clip : nullptr;

    /*
     * Borrow storage only for a real fill run. Nested or reentrant paints own separate runs.
     */
    static thread_local std::vector<Detail::SolidRect> spare;
    std::vector<Detail::SolidRect>                     fills;
    const Common::ScopeExit                            recycle([&]() noexcept {
        if (fills.capacity() > spare.capacity()) {
            fills.clear();
            fills.swap(spare);
        }
    });
    const auto                                         flush = [&] {
        if (!fills.empty()) {
            Detail::DrawSolidRects(canvas, fills);
            fills.clear();
        }
    };
    for (const auto& child : children) {
        if (child->parent_ != this) {
            continue;
        }
        const auto offset = GetChildOffset(*child);
        if (SkColorGetA(child->background_) == SK_AlphaOPAQUE && child->IsPlainFill()) {
            const auto bounds = grid.Snap(child->bounds_.makeOffset(offset));
            if (child->opacity_ > 0 && child->IsPresented() && bounds.isFinite() &&
                SkRect::Intersects(clip, bounds)) {
                if (child->opacity_ < 1) {
                    /*
                     * The device's quad renderer batches varying float colors and preserves
                     * the same premultiplied blending precision as individual rectangle draws.
                     */
                    flush();
                    auto color = SkColor4f::FromColor(child->background_);
                    color.fA   = child->opacity_;
                    canvas.experimental_DrawEdgeAAQuad(
                        bounds, nullptr, SkCanvas::kNone_QuadAAFlags, color, SkBlendMode::kSrcOver);
                    continue;
                }
                if (fills.capacity() == 0) {
                    fills.swap(spare);
                    fills.reserve(std::min(children.size(), Detail::kSolidRectBatchLimit));
                }
                fills.push_back({bounds, child->background_});
                if (fills.size() == Detail::kSolidRectBatchLimit) {
                    flush();
                }
            }
            continue;
        }

        /*
         * Custom rendering may modify the tree or read pixels from preceding siblings.
         */
        flush();
        child->PaintAt(canvas, offset, parentClip);
    }
    flush();
}
}
