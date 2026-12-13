/**
 * @file canvas-layer.cc
 * @brief Cropped CPU and device layers, isolated filtering, and save-stack composition.
 */

#include "canvas-layer.h"
#if defined(XOS_PICASSO_HAS_XPU)
#include "../xpu/core/paint-source.h"
#include "../xpu/core/renderer.h"
#endif
#include "canvas-recorder.h"
#include "recorded-command.h"

#include "composite.h"
#include "failure.h"
#include "rasterizer.h"
#include "../geometry/path-geometry.h"
#include "../geometry/raster-bounds.h"
#include "../geometry/rasterize.h"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <utility>

namespace XOS::Picasso {

namespace {

/**
 * @brief Computes a conservative pixel crop from a clip's curve control hull.
 * @param clip Raster-local clipping path, or null for the full image.
 * @param parent Raster whose image edges limit the layer.
 * @return Integer layer bounds contained by the raster.
 */
Detail::RasterBounds CropBounds(const Path* clip, const Image& parent) noexcept {
    if (clip == nullptr) {
        return {0, 0, parent.Width(), parent.Height()};
    }
    /*
     * The convex hull of the control points bounds each curve without flattening.
     */
    double left   = parent.Width();
    double top    = parent.Height();
    double right  = 0;
    double bottom = 0;
    for (const auto& command : clip->Commands()) {
        const auto count = command.PointCount();
        for (std::size_t i = 0; i < count; ++i) {
            const auto point = command.points_[i];
            left             = std::min(left, point.x_);
            top              = std::min(top, point.y_);
            right            = std::max(right, point.x_);
            bottom           = std::max(bottom, point.y_);
        }
    }
    if (left >= right || top >= bottom) {
        return {};
    }
    return {
        static_cast<int>(std::max(0.0, std::floor(left))),
        static_cast<int>(std::max(0.0, std::floor(top))),
        static_cast<int>(std::min<double>(parent.Width(), std::ceil(right))),
        static_cast<int>(std::min<double>(parent.Height(), std::ceil(bottom))),
    };
}

/**
 * @brief Tests whether rectangle edges already match the integer raster crop.
 * @param a Mapped first corner.
 * @param b Mapped opposite corner.
 * @return Whether the rectangle needs no fractional coverage.
 */
bool IsPixelAligned(Point a, Point b) noexcept {
    return std::floor(a.x_) == a.x_ && std::floor(a.y_) == a.y_ && std::floor(b.x_) == b.x_ &&
           std::floor(b.y_) == b.y_;
}

/**
 * @brief Copies a contained rectangle into a tightly packed image.
 * @param source Raster containing the rectangle.
 * @param destination Packed image with the extent of the rectangle.
 * @param x Horizontal origin in the source.
 * @param y Vertical origin in the source.
 */
void CopyRegion(const Image& source, Image& destination, int x, int y) noexcept {
    const auto input  = source.Pixels();
    const auto output = destination.Pixels();
    const auto width  = static_cast<std::size_t>(destination.Width());
    const auto stride = source.StridePixels();
    for (int row = 0; row < destination.Height(); ++row) {
        std::ranges::copy(
            input.subspan(static_cast<std::size_t>(y + row) * stride + x, width),
            output.subspan(static_cast<std::size_t>(row) * width, width).begin());
    }
}

/**
 * @brief Captures the backdrop crop with the full filter support available at every pixel.
 * @param parent Parent raster with the already drawn background.
 * @param crop Output bounds relative to the parent.
 * @param blur Gaussian backdrop filter.
 * @return Filtered pixels cropped to the layer output.
 */
std::unique_ptr<Image>
CaptureBackdrop(const Image& parent, Detail::RasterBounds crop, const GaussianBlur& blur) {
    const auto [radiusX, radiusY] = blur.PixelSupport();
    const int left                = std::max(0, crop.left_ - radiusX);
    const int top                 = std::max(0, crop.top_ - radiusY);
    /*
     * Cap the right edges before addition to avoid overflow on very tall images.
     */
    const int right  = crop.right_ + std::min(radiusX, parent.Width() - crop.right_);
    const int bottom = crop.bottom_ + std::min(radiusY, parent.Height() - crop.bottom_);
    auto      padded = std::make_unique<Image>(right - left, bottom - top);
    CopyRegion(parent, *padded, left, top);
    blur.Apply(*padded, *padded);
    if (left == crop.left_ && top == crop.top_ && right == crop.right_ && bottom == crop.bottom_) {
        return padded;
    }
    auto backdrop = std::make_unique<Image>(crop.right_ - crop.left_, crop.bottom_ - crop.top_);
    CopyRegion(*padded, *backdrop, crop.left_ - left, crop.top_ - top);
    return backdrop;
}

}

/**
 * @brief Maps user coordinates into the current cropped or root image.
 * @return Raster-local transform.
 */
Affine Canvas::RasterTransform() const noexcept {
    auto transform = state_.transform_;
    transform.tx_ -= state_.origin_.x_;
    transform.ty_ -= state_.origin_.y_;
    return transform;
}

/**
 * @brief Saves the transform and shared clip without masking or copying pixels.
 */
void Canvas::Save() {
    if (recorder_) [[unlikely]] {
        recorder_->Add({Detail::RecordedOp::SAVE});
        return;
    }
    saved_.emplace_back(state_, nullptr);
}

/**
 * @brief Captures a layer with bounds inferred from the clip.
 * @param paint Settings for the eventual layer composition.
 */
void Canvas::SaveLayer(const Paint& paint) {
    if (recorder_) [[unlikely]] {
        recorder_->Add({Detail::RecordedOp::LAYER, {}, paint});
        return;
    }
    BeginLayer(std::nullopt, paint);
}

/**
 * @brief Captures a layer with an explicit user-space boundary.
 * @param bounds User-space rectangle constraining the output.
 * @param paint Settings for the eventual layer composition.
 */
void Canvas::SaveLayer(Rect bounds, const Paint& paint) {
    if (recorder_) [[unlikely]] {
        recorder_->Add({Detail::RecordedOp::LAYER, bounds, paint});
        return;
    }
    BeginLayer(bounds, paint);
}

/**
 * @brief Allocates the layer and its optional backdrop before changing canvas state.
 * @param bounds Optional user boundary that intersects the saved parent clip.
 * @param paint Drawing configuration retained until restoration.
 */
void Canvas::BeginLayer(std::optional<Rect> bounds, const Paint& paint) {
#if defined(XOS_PICASSO_HAS_XPU)
    /*
     * Validate the complete restore operation before changing the save stack.
     * An unavailable device pass must never start a CPU group on this canvas.
     */
    const bool                keepDevice = device_ != nullptr;
    Xpu::Detail::LayerEffects operations;
    if (keepDevice) {
        if (!device_->SupportsLayers()) {
            throw Xpu::UnsupportedOperation("GPU offscreen attachment");
        }
        operations.operation_ = paint.operation_;
        if (!operations.SetColor(paint.layer_color_filter_.get())) {
            throw Xpu::UnsupportedOperation("GPU layer color matrix");
        }
        operations.backdrop_ =
            Detail::BoxKernel::ForBlur(paint.background_blur_.get(), operations.halo_);
        operations.content_ =
            Detail::BoxKernel::ForBlur(paint.content_blur_.get(), operations.halo_);
        if ((paint.content_blur_ && !operations.content_ &&
             paint.content_blur_->PixelSupport() != std::pair{0, 0}) ||
            (paint.background_blur_ && !operations.backdrop_ &&
             paint.background_blur_->PixelSupport() != std::pair{0, 0})) {
            throw Xpu::UnsupportedOperation("GPU blur support exceeds the device tile");
        }
        /*
         * An identity backdrop still groups the foreground with the saved pixels
         * before opacity is applied. Preserve the group without filtering it.
         */
        if (paint.background_blur_ && !operations.backdrop_) {
            operations.backdrop_.emplace();
        }
        if (!device_->SupportsEffects(operations)) {
            throw Xpu::UnsupportedOperation("GPU layer filter combination");
        }
    }
#else
    constexpr bool keepDevice = false;
#endif
    auto outputClip = ClipOutline();

    /*
     * Preserve precise rotated or fractional edges for restoration. An axis-aligned
     * pixel rectangle without an existing clip is represented by its cropped size.
     */
    bool aligned = false;
    if (bounds) {
        if (!(bounds->width_ >= 0 && bounds->height_ >= 0)) {
            Detail::Fail<std::invalid_argument>("Picasso layer bounds must be nonnegative");
        }
        Path local;
        local.AddRectangle({bounds->x_, bounds->y_}, bounds->width_, bounds->height_);
        const auto matrix  = RasterTransform();
        auto       outline = TransformPath(local, matrix);
        if (outputClip) {
            outline = Detail::ResolveDrawPath(
                outline,
                *outputClip,
                PathOperation::INTERSECTION,
                outline.ResolveFillRule(),
                outputClip->ResolveFillRule(),
                paint.tolerance_);
        } else {
            const Point a = matrix.Map({bounds->x_, bounds->y_});
            const Point b = matrix.Map({bounds->x_ + bounds->width_, bounds->y_ + bounds->height_});
            aligned       = matrix.xy_ == 0.0 && matrix.yx_ == 0.0 && IsPixelAligned(a, b);
        }
        outputClip = std::make_shared<const Path>(std::move(outline));
    }
    if (bounds && (bounds->width_ == 0 || bounds->height_ == 0)) {
        outputClip = std::make_shared<const Path>();
    }
    const auto crop   = CropBounds(outputClip.get(), *raster_);
    const bool empty  = crop.IsEmpty() || paint.opacity_ == 0;
    const int  width  = empty ? 0 : crop.right_ - crop.left_;
    const int  height = empty ? 0 : crop.bottom_ - crop.top_;
#if defined(XOS_PICASSO_HAS_XPU)
    /*
     * A discarded empty group still isolates clears from its parent. Its
     * one-pixel attachment is never composed or exposed as a root snapshot.
     */
    Xpu::Detail::Renderer* child = nullptr;
    if (keepDevice) {
        child = device_->BeginLayer(std::max(1, width), std::max(1, height));
        if (!child) {
            throw Xpu::UnsupportedOperation("GPU offscreen target");
        }
    }
#endif

    /*
     * The CPU tile has no result cache because it is consumed only once.
     */
    auto  layer    = std::make_unique<Layer>(width, height, keepDevice);
    auto& record   = *layer;
    record.target_ = raster_;
    record.paint_  = paint;
    record.x_      = crop.left_;
    record.y_      = crop.top_;
    if (!paint.background_blur_) {
        record.reduction_ = Detail::LayerBlur::Resolve(paint.content_blur_.get(), width, height);
    }
#if defined(XOS_PICASSO_HAS_XPU)
    record.parent_ = device_;
    if (keepDevice && record.reduction_) {
        if (device_->GetBackend() == Xpu::Backend::METAL) {
            operations.scale_ = record.reduction_->scale_;
            operations.content_ =
                Detail::BoxKernel::ForBlur(&record.reduction_->kernel_, operations.halo_);
        } else {
            /*
             * Explicit attachment passes reconstruct at full resolution
             * before the original clip, color filter and blend are applied.
             */
            operations.content_.reset();
        }
    }
    record.effects_ = operations;
#endif
    if (!aligned) {
        record.output_clip_ = std::move(outputClip);
    }
    if (!keepDevice && paint.background_blur_ && !record.content_.Pixels().empty()) {
        record.background_ = CaptureBackdrop(*raster_, crop, *paint.background_blur_);
    }

    /*
     * Clip the group once on restore so overlapping draws share the same edge coverage.
     */
    saved_.emplace_back(state_, std::move(layer));
#if defined(XOS_PICASSO_HAS_XPU)
    if (child) {
        device_ = child;
        ++device_layers_;
    }
#endif
    raster_ = &record.content_;
    state_.origin_.x_ += record.x_;
    state_.origin_.y_ += record.y_;
    ResetClip();
}

#if defined(XOS_PICASSO_HAS_XPU)
/**
 * @brief Submit the layer pyramid using the device's existing attachment samplers.
 * @param child Renderer holding the input layer on the parent's queue.
 * @return Final full-sized renderer owned transitively by the input child.
 * @throws Xpu::UnsupportedOperation If any intermediate attachment is unavailable.
 * @throws std::runtime_error On device failure.
 */
Xpu::Detail::Renderer& Canvas::Layer::FilterReduced(Xpu::Detail::Renderer& child) const {
    using Source      = Xpu::Detail::PaintSource;
    const auto& plan  = *reduction_;
    int         width = content_.Width(), height = content_.Height();
    auto*       current = &child;

    /**
     * @brief Encode one dependency between two distinct private targets.
     * @param columns Destination width in pixels.
     * @param rows Destination height in pixels.
     * @param ratio Inverse sampling scale or zero for the convolution pass.
     * @throws std::runtime_error On allocation or submission failure.
     */
    const auto submit = [&](int columns, int rows, double ratio) {
        Image                    descriptor(width, height, std::nullopt);
        Xpu::Detail::PixelSource input{descriptor, 0, 0};
        current->BindLayer(input);
        auto* target = current->BeginLayer(columns, rows);
        if (!target) {
            throw Xpu::UnsupportedOperation("GPU resolution change");
        }

        /*
         * The pattern path interpolates in premultiplied space and rounds
         * half ties down. Both power-of-two transforms are exact in FP32.
         */
        Source                    brush;
        Xpu::Detail::LayerEffects filter;
        if (ratio) {
            brush.mode_ = {
                Source::PATTERN,
                unsigned(BlendOperator::SOURCE),
                unsigned(plan.clamp_),
                unsigned(ImageFilter::BILINEAR)};
            brush.ink_ = {0xffffffffu, 255, 0, 0};
            brush.Map({.xx_ = ratio, .yy_ = ratio});
            input.paint_ = &brush;
        } else {
            filter.content_ = Detail::BoxKernel::ForBlur(&plan.kernel_, filter.halo_);
            input.layer_    = &filter;
        }
        target->DrawSource(
            input,
            {0, 0, columns, rows},
            nullptr,
            FillRule::WINDING,
            false,
            0.1,
            0xffffffffu,
            false);
        current = target;
        width   = columns;
        height  = rows;
    };
    for (int level = 1; level < plan.scale_; level *= 2) {
        submit((width + 1) / 2, (height + 1) / 2, 2);
    }
    submit(width, height, 0);
    submit(content_.Width(), content_.Height(), 1.0 / plan.scale_);
    return *current;
}
#endif

/**
 * @brief Filters the isolated image and blends it against the optionally blurred backdrop.
 * @param record Saved layer with parent destination and drawing configuration.
 */
void Canvas::CompositeLayer(const Layer& record) {
    const auto& paint = record.paint_;
    if (record.content_.Width() == 0 || record.content_.Height() == 0) {
        return;
    }

#if defined(XOS_PICASSO_HAS_XPU)
    if (record.parent_) {
        /*
         * A hardware group reaches the parent through an attachment dependency.
         * The CPU filter and compositor below only accept software groups.
         */
        const auto&              content = record.content_;
        const auto*              clip    = record.output_clip_.get();
        Xpu::Detail::PixelSource source{content, record.x_, record.y_, false, &record.effects_};
        auto*                    current = device_;
        if (record.reduction_ && record.effects_.scale_ == 1) {
            current = &record.FilterReduced(*current);
        }
        current->BindLayer(source);
        record.parent_->DrawSource(
            source,
            {record.x_, record.y_, record.x_ + content.Width(), record.y_ + content.Height()},
            clip,
            clip ? clip->ResolveFillRule() : FillRule::WINDING,
            paint.antialias_ == Antialias::GRAY,
            paint.tolerance_,
            paint.opacity_ * 0x01010101u,
            false);
        return;
    }
#endif

    /*
     * Finish all potentially allocating operations before modifying the parent.
     * Keeping the original layer intact also permits retrying a failed Restore.
     */
    std::unique_ptr<Image> filtered;
    if (record.reduction_) {
        filtered = record.reduction_->Apply(record.content_);
    } else if (paint.content_blur_) {
        filtered = paint.content_blur_->Apply(record.content_);
    }
    if (paint.layer_color_filter_) {
        if (filtered) {
            paint.layer_color_filter_->Apply(*filtered);
        } else {
            filtered = std::make_unique<Image>(record.content_.Width(), record.content_.Height());
            paint.layer_color_filter_->Apply(record.content_, *filtered);
        }
    }
    const Image& content = filtered ? *filtered : record.content_;
    Image&       parent  = *record.target_;
    if (!record.output_clip_ && !record.background_) {
        Detail::RasterBlit(
            parent,
            {0, 0, parent.Width(), parent.Height()},
            content,
            record.x_,
            record.y_,
            paint.operation_,
            paint.opacity_);
        return;
    }

    /*
     * The backdrop replaces the underlying pixels within the group. Its contribution
     * and the foreground share a single opacity and clip interpolation.
     */
    const auto pixels       = content.Pixels();
    const auto parentPixels = parent.Pixels();
    const auto backdrop     = record.background_
                                  ? std::span<const std::uint32_t>(record.background_->Pixels())
                                  : std::span<const std::uint32_t>{};
    const auto width        = static_cast<std::size_t>(content.Width());
    const auto stride       = parent.StridePixels();

    /*
     * Scan conversion emits constant-coverage stretches directly. Avoid allocating
     * and reading a second raster for a clip that will only be consumed once.
     */
    /**
     * @brief Applies coverage and compositing to corresponding spans of a saved layer.
     * @details The region is in parent pixels and its mask is geometric coverage from 0 to 255.
     */
    auto compose = [&](Detail::RasterBounds region, unsigned mask) {
        const unsigned coverage = (mask * paint.opacity_ + 127) / 255;
        const auto     count    = static_cast<std::size_t>(region.right_ - region.left_);
        for (int y = region.top_; y < region.bottom_; ++y) {
            const auto offset = (y - record.y_) * width + (region.left_ - record.x_);
            const auto src    = pixels.subspan(offset, count);
            const auto dst    = parentPixels.subspan(y * stride + region.left_, count);
            if (backdrop.empty()) {
                Detail::CompositeImageSpan(dst, src, coverage, paint.operation_);
            } else if (coverage == 255) {
                /*
                 * An opaque group replaces the covered backdrop. Both copies
                 * touch one short row, which also allows SIMD foreground blending.
                 */
                std::ranges::copy(backdrop.subspan(offset, count), dst.begin());
                Detail::CompositeImageSpan(dst, src, coverage, paint.operation_);
            } else {
                for (std::size_t x = 0; x < count; ++x) {
                    const auto result =
                        Detail::CompositePixel(backdrop[offset + x], src[x], 255, paint.operation_);
                    dst[x] =
                        Detail::CompositePixel(dst[x], result, coverage, BlendOperator::SOURCE);
                }
            }
        }
    };
    /*
     * Preserve the parent-space coordinates used by the device mesh. Shifting
     * the clip before integration can change rounding at half-coverage ties.
     * Only translate the index into the cropped foreground and backdrop.
     */
    const Detail::RasterBounds bounds{
        record.x_, record.y_, record.x_ + content.Width(), record.y_ + content.Height()};
    if (!record.output_clip_) {
        compose(bounds, 255);
        return;
    }
    Detail::RasterizePath(
        *record.output_clip_,
        bounds,
        record.output_clip_->ResolveFillRule(),
        paint.antialias_,
        paint.tolerance_,
        &compose,
        [](void* data, Detail::RasterBounds region, unsigned mask) {
            (*static_cast<decltype(compose)*>(data))(region, mask);
        });
}

/**
 * @brief Composites an isolated layer if present and pops the saved state.
 * @return Whether a saved state was available.
 */
bool Canvas::Restore() {
    if (recorder_) [[unlikely]] {
        if (recorder_->saves_.empty()) {
            return false;
        }
        recorder_->Add({Detail::RecordedOp::RESTORE});
        return true;
    }
    if (saved_.empty()) {
        return false;
    }
    if (const auto& layer = saved_.back().second) {
        CompositeLayer(*layer);
    }
    DiscardState();
    return true;
}

/**
 * @brief Restores the saved target and state, dropping any uncomposited content.
 */
void Canvas::DiscardState() noexcept {
    if (recorder_) [[unlikely]] {
        recorder_->Discard();
        return;
    }
    auto& [parent, layer] = saved_.back();
    if (layer) {
        raster_ = layer->target_;
#if defined(XOS_PICASSO_HAS_XPU)
        if (layer->parent_) {
            device_ = layer->parent_;
        }
#endif
    }
    state_ = std::move(parent);
    saved_.pop_back();
}

}
