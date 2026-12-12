/**
 * @file canvas.cc
 * @brief Native drawing state, geometric clipping and transformed drawing.
 */

#include "canvas.h"
#if defined(XOS_PICASSO_HAS_XPU)
#include "../xpu/core/renderer.h"
#endif
#include "canvas-recorder.h"
#include "recorded-command.h"
#include "../images/image-snapshot.h"
#include "canvas-layer.h"
#include "composite.h"
#include "failure.h"

#include "rasterizer.h"
#include "solid-tile-cache.h"
#include "../images/image-pattern.h"
#include "../opt/fill.h"

#include "../geometry/coverage-cache.h"
#include "../geometry/path-geometry.h"
#include "../geometry/path-operation.h"
#include "../geometry/rasterize.h"
#include "../geometry/stroke.h"
#include "../geometry/stroke-cache.h"

#include <algorithm>
#include <cmath>
#include <functional>
#include <limits>
#include <stdexcept>
#include <type_traits>
#include <utility>

namespace XOS::Picasso {

namespace {

/**
 * @brief Recognizes clips that can be applied by restricting raster coordinates.
 * @param path Normalized path in active raster coordinates.
 * @return Exact integer bounds for a rectangular or empty clip, if available.
 */
std::optional<Detail::RasterBounds> IntegerClip(const Path& path) noexcept {
    if (path.Commands().empty()) {
        return Detail::RasterBounds{};
    }
    const auto rectangle = Detail::FindPathRectangle(path);
    if (!rectangle) {
        return std::nullopt;
    }
    const auto left   = rectangle->top_left_;
    const auto top    = rectangle->top_;
    const auto right  = rectangle->top_right_;
    const auto bottom = rectangle->bottom_;
    if (std::floor(left) != left || std::floor(top) != top || std::floor(right) != right ||
        std::floor(bottom) != bottom) {
        return std::nullopt;
    }
    return Detail::RasterBounds{
        static_cast<int>(left),
        static_cast<int>(top),
        static_cast<int>(right),
        static_cast<int>(bottom),
    };
}

/**
 * @brief Checks whether path placement is a representable integer translation.
 * @param transform Current raster transformation.
 * @return Whether the transform preserves pixel positions up to a signed integer offset.
 */
bool IsPixelTranslation(const Affine& transform) noexcept {
    constexpr double kMaximumOffset = 2097152.0;
    return transform.xx_ == 1.0 && transform.yy_ == 1.0 && transform.yx_ == 0.0 &&
           transform.xy_ == 0.0 && std::abs(transform.tx_) <= kMaximumOffset &&
           std::abs(transform.ty_) <= kMaximumOffset &&
           std::floor(transform.tx_) == transform.tx_ && std::floor(transform.ty_) == transform.ty_;
}

/**
 * @brief Applies the current transformation and clip before antialiased rasterization.
 * @param image Destination image.
 * @param bounds Raster bounds after integer clipping.
 * @param transform Current user-to-device map.
 * @param clip Normalized device clip or null for full visibility.
 * @param path Geometry in user coordinates.
 * @param paint Solid color or device-space gradient.
 * @param rule Interior rule for the path.
 * @param tolerance Curve deviation in device units.
 * @param operation Current compositing operator.
 * @param antialias Current coverage sampling mode.
 * @param opacity Paint coverage multiplier.
 * @param origin Raster origin in root device space for gradients.
 * @param cache Optional coverage cache for solid and gradient paths.
 * @param gradientMap Optional map from root pixels to gradient source coordinates.
 */
void DrawGeometry(
    Image&                 image,
    Detail::RasterBounds   bounds,
    const Affine&          transform,
    const Path*            clip,
    const Path&            path,
    const auto&            paint,
    FillRule               rule,
    double                 tolerance,
    BlendOperator          operation,
    Antialias              antialias,
    unsigned               opacity,
    Point                  origin      = {},
    Detail::CoverageCache* cache       = nullptr,
    const Affine*          gradientMap = nullptr) {
    /*
     * Borrow the original path with identity mapping. Device-space clipping
     * evaluates the intersection before coverage, avoiding repeated edge blending.
     */
    if (bounds.IsEmpty()) {
        return;
    }
    const bool reusablePlacement =
        cache && !clip && IsPixelTranslation(transform) &&
        !std::is_same_v<std::decay_t<decltype(paint)>, Detail::ImageSampler>;
    const Point translation = reusablePlacement ? Point{transform.tx_, transform.ty_} : Point{};
    Path        transformed;
    const Path* source = &path;
    if (!reusablePlacement && !transform.IsIdentity()) {
        transformed = TransformPath(path, transform);
        source      = &transformed;
    }
    /*
     * Device gradients retain their root-space sample positions on cropped layers.
     */
    /**
     * @brief Paints the device geometry with the selected source.
     * @param geometry Device-space path.
     * @param fillRule Winding convention of the resolved path.
     */
    const auto rasterize = [&](const Path& geometry, FillRule fillRule) {
        if constexpr (std::is_same_v<std::decay_t<decltype(paint)>, Gradient>) {
            Detail::RasterFill(
                image,
                bounds,
                geometry,
                paint,
                fillRule,
                operation,
                antialias,
                tolerance,
                opacity,
                origin,
                cache,
                translation,
                gradientMap);
        } else if constexpr (std::is_same_v<std::decay_t<decltype(paint)>, std::uint32_t>) {
            Detail::RasterFill(
                image,
                bounds,
                geometry,
                paint,
                fillRule,
                operation,
                antialias,
                tolerance,
                opacity,
                cache,
                translation);
        } else {
            Detail::RasterFill(
                image, bounds, geometry, paint, fillRule, operation, antialias, tolerance, opacity);
        }
    };
    if (clip == nullptr) {
        rasterize(*source, rule);
    } else {
        const auto visible = CombinePaths(
            *source, *clip, PathOperation::INTERSECTION, rule, clip->ResolveFillRule(), tolerance);
        rasterize(visible, visible.ResolveFillRule());
    }
}

/**
 * @brief Handles a solid rectangle whenever its transformed sides remain axis-aligned.
 * @param target Draw destination.
 * @param bounds Raster bounds after integer clipping.
 * @param transform Current user-to-device map.
 * @param rectangle Rectangle in user coordinates.
 * @param color Premultiplied ARGB source.
 * @param operation Compositing operator.
 * @param antialias Geometry sampling mode.
 * @param opacity Paint coverage multiplier.
 * @return Whether the rectangle was drawn.
 */
bool DrawAxisAlignedRectangle(
    Image&               target,
    Detail::RasterBounds bounds,
    const Affine&        transform,
    Rect                 rectangle,
    std::uint32_t        color,
    BlendOperator        operation,
    Antialias            antialias,
    unsigned             opacity) {
    if (transform.xy_ != 0.0 || transform.yx_ != 0.0) {
        return false;
    }
    const Point origin = transform.Map({rectangle.x_, rectangle.y_});
    const Point end =
        transform.Map({rectangle.x_ + rectangle.width_, rectangle.y_ + rectangle.height_});
    Detail::RasterFillRectangle(
        target,
        bounds,
        {origin.x_, origin.y_, end.x_ - origin.x_, end.y_ - origin.y_},
        color,
        operation,
        antialias,
        opacity);
    return true;
}

}

/**
 * @brief Creates the canvas with the default drawing state.
 * @param image Destination for immediate drawing.
 */
Canvas::Canvas(Image& image) noexcept : image_(&image), raster_(image_) {
}

/**
 * @brief Owns the software target and initializes optional presentation state.
 * @param owned Native image or wrapper around caller-owned pixels.
 * @param output Optional strided pixel buffer for explicit flushes.
 * @param window Optional native-window adapter.
 * @param ownedWindow Adapter ownership, when transferred.
 */
Canvas::Canvas(
    std::unique_ptr<Image>         owned,
    std::optional<PixelBuffer>     output,
    WindowSurface*                 window,
    std::unique_ptr<WindowSurface> ownedWindow) noexcept
    : owned_(std::move(owned)),
      image_(owned_.get()),
      raster_(image_),
      output_(output),
      window_(window),
      owned_window_(std::move(ownedWindow)) {
}

#if defined(XOS_PICASSO_HAS_XPU)
/**
 * @brief Keep a stable native raster for snapshots and mixed software draws.
 * @param width Device width in pixels.
 * @param height Device height in pixels.
 * @param host API choice and optional borrowed handles.
 * @throws std::invalid_argument For inconsistent dimensions or host objects.
 * @throws std::runtime_error On device failure.
 */
Canvas::Canvas(int width, int height, const Xpu::HostContext& host)
    : device_(std::make_unique<Xpu::Detail::Renderer>(width, height, host)),
      owned_(std::make_unique<Image>(width, height)),
      image_(owned_.get()),
      raster_(image_) {
}

/**
 * @brief Invalidate state touched by the host GL context.
 */
void Canvas::ResetStatus() noexcept {
    if (device_) {
        device_->ResetStatus();
    }
}

/**
 * @brief Report the allocated graphics API even during software composition.
 * @return Hardware API or no value for ordinary canvases.
 */
std::optional<Xpu::Backend> Canvas::GetBackend() const noexcept {
    return device_ ? std::optional(device_->GetBackend()) : std::nullopt;
}

/**
 * @brief Wait for pending device work or present the software canvas.
 * @throws std::runtime_error On submission failure.
 */
void Canvas::Wait() {
    if (device_) {
        device_->Wait();
    } else {
        Flush();
    }
}

/**
 * @brief Snapshot the root surface without changing the drawing state.
 * @return Independent premultiplied raster.
 * @throws std::runtime_error On readback failure.
 */
std::unique_ptr<Image> Canvas::Readback() {
    auto result = std::make_unique<Image>(Width(), Height());
    if (device_ && !software_) {
        device_->Read(*result);
    } else {
        Target().CopyTo(*result);
    }
    return result;
}

/**
 * @brief Materialize previous GPU commands once before drawing into the root image.
 * @throws std::runtime_error On readback failure.
 */
void Canvas::UseRaster() {
    if (device_ && !software_) {
        device_->Read(*image_);
        software_ = true;
    }
}

/**
 * @brief Use the shared stroke, transform and clip pipeline for nontrivial rectangles.
 * @param rectangle User-space bounds.
 * @param paint Source and geometry parameters.
 * @throws std::invalid_argument For invalid geometry.
 */
void Canvas::DrawDeviceRect(Rect rectangle, const Paint& paint) {
    const auto& transform = state_.transform_;
    if (paint.style_ != PaintStyle::FILL || state_.clip_ || transform.xy_ != 0 ||
        transform.yx_ != 0 || paint.gradient_ || paint.pattern_ ||
        paint.operation_ != BlendOperator::SOURCE_OVER) {
        Path path;
        path.AddRectangle({rectangle.x_, rectangle.y_}, rectangle.width_, rectangle.height_);
        Draw(path, paint);
        return;
    }
    device_->DrawRect(
        rectangle,
        transform,
        paint.antialias_ == Antialias::GRAY,
        Detail::ScalePixel(paint.color_, paint.opacity_));
}
#endif

/**
 * @brief Transfers the target, active pixels and save stack together.
 * @param other Source canvas.
 */
Canvas::Canvas(Canvas&& other) noexcept = default;

/**
 * @brief Replaces the target and its accumulated drawing state.
 * @param other Source canvas.
 * @return This canvas.
 */
Canvas& Canvas::operator=(Canvas&& other) noexcept = default;

/**
 * @brief Destroys outstanding layers and owned presentation resources.
 */
Canvas::~Canvas() = default;

/**
 * @brief Allocates the software backing image for the current drawable size.
 * @param surface External window adapter.
 * @return Ready-to-draw window canvas.
 */
Canvas Canvas::ForWindow(WindowSurface& surface) {
    const auto [width, height] = surface.PixelSize();
    return Canvas(std::make_unique<Image>(width, height), std::nullopt, &surface);
}

/**
 * @brief Retains a transferable presentation adapter and creates its software backing image.
 * @param surface Owned native or external display adapter.
 * @return Canvas presenting through the supplied adapter.
 */
Canvas Canvas::ForWindow(std::unique_ptr<WindowSurface> surface) {
    if (!surface) {
        Detail::Fail<std::invalid_argument>("Picasso requires a window adapter");
    }
    auto* view                 = surface.get();
    const auto [width, height] = view->PixelSize();
    return Canvas(std::make_unique<Image>(width, height), std::nullopt, view, std::move(surface));
}

/**
 * @brief Draws directly into non-owning native pixel storage.
 * @param width Image width in pixels.
 * @param height Image height in pixels.
 * @param pixels Caller-owned native premultiplied words.
 * @return Canvas backed by the supplied memory.
 */
Canvas Canvas::ForMemory(int width, int height, std::span<std::uint32_t> pixels) {
    return Canvas(std::unique_ptr<Image>(new Image(width, height, pixels)), std::nullopt, nullptr);
}

/**
 * @brief Creates a converted backing image and remembers its external storage.
 * @param pixels External pixels and their layout.
 * @return Canvas that exports pixels on Flush.
 */
Canvas Canvas::ForMemory(PixelBuffer pixels) {
    return Canvas(Image::FromPixels(pixels), pixels, nullptr);
}

/**
 * @brief Converts external memory or hands the complete current raster to the window.
 */
void Canvas::Flush() {
#if defined(XOS_PICASSO_HAS_XPU)
    if (device_) {
        device_->Flush();
        return;
    }
#endif
    if (output_) {
        image_->CopyTo(*output_);
    } else if (window_) {
        const auto [width, height] = window_->PixelSize();
        if (width != image_->Width() || height != image_->Height()) {
            Detail::Fail<std::runtime_error>(
                "Picasso window resized; create a canvas for its new size");
        }
        window_->Present(*image_);
    }
}

/**
 * @brief Provides the current native raster.
 * @return Borrowed image for sampling, filtering, or export.
 */
const Image& Canvas::Target() const {
#if defined(XOS_PICASSO_HAS_XPU)
    if (device_ && !software_) {
        device_->Read(*image_);
    }
#endif
    return recorder_ ? recorder_->Preview() : *image_;
}

/**
 * @brief Returns the backing raster width.
 * @return Device-pixel width.
 */
int Canvas::Width() const noexcept {
    return recorder_ ? recorder_->width_ : image_->Width();
}

/**
 * @brief Returns the backing raster height.
 * @return Device-pixel height.
 */
int Canvas::Height() const noexcept {
    return recorder_ ? recorder_->height_ : image_->Height();
}

/**
 * @brief Describes current storage and any known output layout.
 * @return Device-pixel extent, actual stride and alignment, and presentation metadata.
 */
CanvasInfo Canvas::GetInfo() const {
    constexpr auto kNative = PixelFormat::ARGB32_PREMULTIPLIED;
    CanvasInfo     info{
        Width(),
        Height(),
        image_->RowBytes(),
        image_->Alignment(),
        image_->RowAlignment(),
        kNative,
        owned_ ? CanvasTarget::DIRECT_MEMORY : CanvasTarget::IMAGE,
        kNative,
        image_->RowBytes(),
        SubpixelOrder::UNKNOWN};
#if defined(XOS_PICASSO_HAS_XPU)
    if (device_) {
        info.target_ = CanvasTarget::GPU;
        info.output_stride_.reset();
    }
#endif
    if (output_) {
        info.target_         = CanvasTarget::CONVERTED_MEMORY;
        info.output_format_  = output_->format_;
        info.output_stride_  = output_->RowBytes();
        info.subpixel_order_ = output_->subpixel_order_;
    } else if (window_) {
        info.target_         = CanvasTarget::WINDOW;
        info.output_format_  = window_->OutputFormat();
        info.output_stride_  = window_->OutputRowBytes();
        info.subpixel_order_ = window_->DisplaySubpixelOrder();
    }
    if (recorder_) {
        info.target_ = CanvasTarget::RECORDING;
        info.output_format_.reset();
        info.output_stride_.reset();
    }
    if (mapping_) {
        info.output_format_ = PixelFormat::BGRA8888_PREMULTIPLIED;
    }
    if (subpixel_order_) {
        info.subpixel_order_ = *subpixel_order_;
    }
    return info;
}

/**
 * @brief Sets a display-layout override without changing rendering or buffer encoding.
 * @param order Physical subpixel arrangement reported by the caller.
 */
void Canvas::SetSubpixelOrder(SubpixelOrder order) noexcept {
    subpixel_order_ = order;
}

/**
 * @brief Reports whether the canvas is explicitly clipped.
 * @return Whether a user-established path clip is active.
 */
bool Canvas::HasClip() const noexcept {
    return recorder_ ? recorder_->clipped_ : static_cast<bool>(state_.clip_);
}

/**
 * @brief Copies the current coordinate mapping.
 * @return Affine user-to-device transformation.
 */
Affine Canvas::GetTransform() const noexcept {
    return state_.transform_;
}

/**
 * @brief Encodes the current native raster as PNG.
 * @return Encoded PNG bytes.
 */
std::vector<std::uint8_t> Canvas::EncodePng() const {
    return Target().EncodePng();
}

#if defined(XOS_PICASSO_HAS_FILE_IO)
/**
 * @brief Encodes current canvas contents without changing drawing state.
 * @param path PNG destination file.
 */
void Canvas::SavePng(const std::filesystem::path& path) const {
    Target().SavePng(path);
}
#endif

/**
 * @brief Resolves fill and stroke geometry from an explicit paint and draws once.
 * @param path Geometry in user coordinates.
 * @param paint Drawing configuration that remains separate from the active state.
 */
void Canvas::Draw(const Path& path, const Paint& paint) {
    if (recorder_) [[unlikely]] {
        recorder_->Add({Detail::RecordedOp::PATH, std::make_shared<const Path>(path), paint});
        return;
    }
    DrawPlaced(path, paint, RasterTransform());
}

/**
 * @brief Folds a per-draw translation into the raster transform without saving state.
 * @param path Geometry to position.
 * @param offset Translation applied before the current transform.
 * @param paint Rendering settings for the draw.
 */
void Canvas::Draw(const Path& path, Point offset, const Paint& paint) {
    if (recorder_) [[unlikely]] {
        recorder_->Add(
            {Detail::RecordedOp::PATH, std::make_shared<const Path>(path), paint, offset});
        return;
    }
    const Affine shift{.tx_ = offset.x_, .ty_ = offset.y_};
    DrawPlaced(path, paint, shift.FollowedBy(RasterTransform()));
}

/**
 * @brief Composites the transparent exterior as well as the interior of a shape.
 * @param paint Paint carrying the unbounded operator.
 * @param draw Callback receiving the isolated canvas, source-over paint and raster crop.
 */
void Canvas::DrawUnbounded(const Paint& paint, const auto& draw) {
    const auto bounds = RasterClip();
    if (bounds.IsEmpty()) {
        return;
    }
    Image  source(bounds.right_ - bounds.left_, bounds.bottom_ - bounds.top_);
    Canvas isolated(source);
    isolated.state_.transform_ = state_.transform_;
    isolated.state_.origin_ = {state_.origin_.x_ + bounds.left_, state_.origin_.y_ + bounds.top_};
    auto ink                = paint;
    ink.SetOperator(BlendOperator::SOURCE_OVER);
    draw(isolated, ink, bounds);
    /**
     * @brief Applies the operator first, then interpolates with the independent clip.
     * @param region Covered pixels on the original raster.
     * @param coverage Current geometric clip alpha.
     */
    auto apply = [&](Detail::RasterBounds region, unsigned coverage) {
        for (int y = region.top_; y < region.bottom_; ++y) {
            auto dst = raster_->Pixels().subspan(
                static_cast<std::size_t>(y) * raster_->StridePixels() + region.left_,
                region.right_ - region.left_);
            const auto src = source.Pixels().subspan(
                static_cast<std::size_t>(y - bounds.top_) * source.Width() + region.left_ -
                    bounds.left_,
                dst.size());
            Detail::CompositeImageSpan(dst, src, coverage, paint.operation_);
        }
    };
    if (const auto* clip = PathClip()) {
        Detail::RasterizePath(
            *clip,
            bounds,
            clip->ResolveFillRule(),
            Antialias::GRAY,
            paint.tolerance_,
            &apply,
            [](void* context, Detail::RasterBounds region, unsigned coverage) {
                (*static_cast<decltype(apply)*>(context))(region, coverage);
            },
            coverage_cache_.get());
    } else {
        apply(bounds, 255);
    }
}

/**
 * @brief Resolves and paints a path with a supplied raster placement.
 * @param path Geometry to draw.
 * @param paint Rendering settings for the draw.
 * @param placement User-to-raster transform for this draw.
 * @param immutable Optional ownership of the original immutable path.
 */
void Canvas::DrawPlaced(
    const Path&                        path,
    const Paint&                       paint,
    const Affine&                      placement,
    const std::shared_ptr<const Path>& immutable) {
#if defined(XOS_PICASSO_HAS_XPU)
    if (device_ &&
        (paint.gradient_ || paint.pattern_ || paint.operation_ != BlendOperator::SOURCE_OVER)) {
        UseRaster();
    }
#endif
    if (Detail::IsUnbounded(paint.operation_)) {
        DrawUnbounded(paint, [&](Canvas& target, const Paint& ink, Detail::RasterBounds crop) {
            auto local = placement;
            local.tx_ -= crop.left_;
            local.ty_ -= crop.top_;
            target.DrawPlaced(path, ink, local, immutable);
        });
        return;
    }
    if (paint.opacity_ == 0 || std::as_const(*raster_).Pixels().empty()) {
        return;
    }
    FillRule    rule = path.ResolveFillRule(paint.fill_rule_);
    Path        outline;
    const Path* shape = &path;
    if (paint.style_ != PaintStyle::FILL) {
        const bool fill = paint.style_ == PaintStyle::FILL_AND_STROKE;
#if defined(XOS_PICASSO_COVERAGE_CACHE)
        if (!stroke_cache_) {
            stroke_cache_ = std::make_unique<Detail::StrokeCache>();
        }
        shape = &stroke_cache_->Resolve(
            path,
            paint.stroke_,
            paint.tolerance_,
            fill,
            rule,
            !fill && paint.antialias_ == Antialias::GRAY,
            outline);
#else
        outline = StrokeOutline(path, paint.stroke_, paint.tolerance_);
        if (fill) {
            outline = CombinePaths(
                path, outline, PathOperation::UNION, rule, FillRule::WINDING, paint.tolerance_);
        }
        shape = &outline;
#endif
        rule = shape->ResolveFillRule();
    }
#if defined(XOS_PICASSO_HAS_XPU)
    if (device_ && !software_) {
        device_->Draw(
            *shape,
            placement,
            state_.clip_.get(),
            rule,
            paint.antialias_ == Antialias::GRAY,
            paint.tolerance_,
            Detail::ScalePixel(paint.color_, paint.opacity_));
        return;
    }
#endif
#if defined(XOS_PICASSO_COVERAGE_CACHE)
    /*
     * Plain rectangles still go directly through the geometric fast path.
     * Allocate cache storage only once a more complex canvas draw needs it.
     */
    if (!coverage_cache_ && (shape->Commands().size() > 5 || state_.clip_ ||
                             std::ranges::any_of(shape->Commands(), [](const PathCommand& command) {
                                 return command.IsCurve();
                             }))) {
        coverage_cache_ = std::make_unique<Detail::CoverageCache>();
    }
#endif
#if defined(XOS_PICASSO_COVERAGE_CACHE)
    if (coverage_cache_ && !paint.gradient_ && !paint.pattern_ &&
        paint.operation_ == BlendOperator::SOURCE_OVER && PathClip() == nullptr &&
        IsPixelTranslation(placement) &&
        (immutable || placement.tx_ != 0.0 || placement.ty_ != 0.0 ||
         (paint.opacity_ == 255 && (paint.color_ >> 24) == 255 &&
          coverage_cache_->Repeated(*shape, rule, paint.antialias_, paint.tolerance_)))) {
        if (!solid_tiles_) {
            solid_tiles_ = std::make_unique<Detail::SolidTileCache>();
        }
        const auto retained =
            shape == &path ? immutable : (stroke_cache_ ? stroke_cache_->Retain(*shape) : nullptr);
        if (solid_tiles_->Draw(
                *raster_,
                RasterClip(),
                *shape,
                retained,
                static_cast<int>(placement.tx_),
                static_cast<int>(placement.ty_),
                paint.color_,
                rule,
                paint.antialias_,
                paint.tolerance_,
                paint.opacity_)) {
            return;
        }
    }
#endif
    if (paint.pattern_) {
        const auto sampler = paint.pattern_->Sampler(placement, paint.image_filter_);
        if (sampler) {
            DrawGeometry(
                *raster_,
                RasterClip(),
                placement,
                PathClip(),
                *shape,
                *sampler,
                rule,
                paint.tolerance_,
                paint.operation_,
                paint.antialias_,
                paint.opacity_);
        }
        return;
    }
    if (paint.gradient_) {
        std::optional<Affine> gradientMap;
        if (paint.gradient_->to_user_) {
            /*
             * Restore the root origin after folding the draw placement into the shader.
             * Raster gradient sampling already includes that origin for saved layers.
             */
            auto rootPlacement = placement;
            rootPlacement.tx_ += state_.origin_.x_;
            rootPlacement.ty_ += state_.origin_.y_;
            gradientMap = paint.gradient_->to_user_->FollowedBy(rootPlacement).Inverse();
            if (!gradientMap) {
                return;
            }
        }
        DrawGeometry(
            *raster_,
            RasterClip(),
            placement,
            PathClip(),
            *shape,
            *paint.gradient_,
            rule,
            paint.tolerance_,
            paint.operation_,
            paint.antialias_,
            paint.opacity_,
            state_.origin_,
            coverage_cache_.get(),
            gradientMap ? &*gradientMap : nullptr);
    } else {
        DrawGeometry(
            *raster_,
            RasterClip(),
            placement,
            PathClip(),
            *shape,
            paint.color_,
            rule,
            paint.tolerance_,
            paint.operation_,
            paint.antialias_,
            paint.opacity_,
            state_.origin_,
            coverage_cache_.get());
    }
}

/**
 * @brief Draws a rectangle using explicit reusable paint.
 * @param rectangle Geometry in user coordinates.
 * @param paint Coverage, source, and fill or stroke configuration.
 */
void Canvas::DrawRect(Rect rectangle, const Paint& paint) {
#if defined(XOS_PICASSO_HAS_XPU)
    if (device_ && !software_) {
        DrawDeviceRect(rectangle, paint);
        return;
    }
#endif
    if (recorder_) [[unlikely]] {
        recorder_->Add({Detail::RecordedOp::RECT, rectangle, paint});
        return;
    }
    if (Detail::IsUnbounded(paint.operation_)) {
        DrawUnbounded(paint, [&](Canvas& target, const Paint& ink, Detail::RasterBounds) {
            target.DrawRect(rectangle, ink);
        });
        return;
    }
    if (paint.opacity_ == 0 || std::as_const(*raster_).Pixels().empty()) {
        return;
    }
    if (paint.style_ == PaintStyle::FILL && !paint.gradient_ && !paint.pattern_ &&
        PathClip() == nullptr &&
        DrawAxisAlignedRectangle(
            *raster_,
            RasterClip(),
            RasterTransform(),
            rectangle,
            paint.color_,
            paint.operation_,
            paint.antialias_,
            paint.opacity_)) {
        return;
    }
    if (paint.style_ == PaintStyle::FILL && paint.gradient_ && !paint.gradient_->to_user_ &&
        PathClip() == nullptr && RasterTransform().IsIdentity()) {
        Detail::RasterFillRectangle(
            *raster_,
            RasterClip(),
            rectangle,
            *paint.gradient_,
            paint.operation_,
            paint.antialias_,
            paint.opacity_,
            state_.origin_);
        return;
    }
    Path path;
    path.AddRectangle({rectangle.x_, rectangle.y_}, rectangle.width_, rectangle.height_);
    Draw(path, paint);
}

/**
 * @brief Draws packed pixel rectangles through the integer compositor when possible.
 * @param x Left in user coordinates.
 * @param y Top in user coordinates.
 * @param width Positive horizontal extent.
 * @param height Positive vertical extent.
 * @param paint Raster settings for the draw.
 */
void Canvas::DrawRect(int x, int y, int width, int height, const Paint& paint) {
#if defined(XOS_PICASSO_HAS_XPU)
    if (device_ && !software_) {
        if (width > 0 && height > 0) {
            DrawDeviceRect({double(x), double(y), double(width), double(height)}, paint);
        }
        return;
    }
#endif
    if (recorder_) [[unlikely]] {
        recorder_->AddRectangle({x, y, width, height}, paint);
        return;
    }
    if (Detail::IsUnbounded(paint.operation_)) {
        DrawUnbounded(paint, [&](Canvas& target, const Paint& ink, Detail::RasterBounds) {
            target.DrawRect(x, y, width, height, ink);
        });
        return;
    }
    if (width <= 0 || height <= 0 || paint.opacity_ == 0 ||
        std::as_const(*raster_).Pixels().empty()) {
        return;
    }
    if (paint.style_ == PaintStyle::FILL && !paint.gradient_ && !paint.pattern_ &&
        (PathClip() == nullptr || state_.region_clip_) && RasterTransform().IsIdentity()) {
        if (state_.region_clip_ && !state_.rect_clip_) {
            const auto draw =
                Detail::ClipRectangle(x, y, width, height, raster_->Width(), raster_->Height());
            for (const auto band : state_.region_clip_->Rectangles()) {
                if (band.top_ >= draw.bottom_) {
                    break;
                }
                if (!band.Intersect(draw).IsEmpty()) {
                    Detail::RasterFillRectangle(
                        *raster_,
                        band,
                        x,
                        y,
                        width,
                        height,
                        paint.color_,
                        paint.operation_,
                        paint.opacity_);
                }
            }
            return;
        }
        Detail::RasterFillRectangle(
            *raster_,
            RasterClip(),
            x,
            y,
            width,
            height,
            paint.color_,
            paint.operation_,
            paint.opacity_);
        return;
    }
    DrawRect({double(x), double(y), double(width), double(height)}, paint);
}

/**
 * @brief Replaces the current user coordinate map.
 * @param transform New user-to-device map.
 */
void Canvas::SetTransform(const Affine& transform) noexcept {
    if (recorder_) [[unlikely]] {
        recorder_->rectangle_key_ = 0;
    }
    state_.transform_ = transform;
}

/**
 * @brief Maps user coordinates directly to device coordinates for subsequent drawing.
 */
void Canvas::ResetTransform() noexcept {
    SetTransform({});
}

/**
 * @brief Prepends the given mapping in application order.
 * @param transform Mapping performed before the existing one.
 */
void Canvas::Concat(const Affine& transform) noexcept {
    SetTransform(transform.FollowedBy(state_.transform_));
}

/**
 * @brief Replaces the entire destination raster.
 * @param color Premultiplied ARGB color to store.
 */
void Canvas::Clear(std::uint32_t color) {
#if defined(XOS_PICASSO_HAS_XPU)
    if (device_ && raster_ == image_) {
        device_->Clear(color);
        software_ = false;
        return;
    }
#endif
    if (recorder_) [[unlikely]] {
        recorder_->Add({Detail::RecordedOp::CLEAR, {}, {}, {}, color});
        return;
    }
    Detail::FillPixelRows(
        raster_->Pixels(),
        raster_->StridePixels(),
        static_cast<std::size_t>(raster_->Width()),
        static_cast<std::size_t>(raster_->Height()),
        color);
}

/**
 * @brief Fills the current clip on the active layer.
 * @param paint Source and compositing settings.
 */
void Canvas::DrawPaint(const Paint& paint) {
#if defined(XOS_PICASSO_HAS_XPU)
    /*
     * A solid paint covers the device clip independently of the user transform and pen.
     * Keep source-over on the current queue even when its opacity is fractional.
     */
    if (device_ && !software_ && !paint.pattern_ && !paint.gradient_ &&
        paint.operation_ == BlendOperator::SOURCE_OVER) {
        const auto color = Detail::ScalePixel(paint.color_, paint.opacity_);
        if (state_.clip_) {
            device_->Draw(
                *state_.clip_, {}, nullptr, FillRule::WINDING, true, paint.tolerance_, color);
        } else {
            device_->DrawRect({0, 0, double(Width()), double(Height())}, {}, false, color);
        }
        return;
    }
    UseRaster();
#endif
    if (recorder_) [[unlikely]] {
        recorder_->Add({Detail::RecordedOp::PAINT, {}, paint});
        return;
    }
    if (paint.pattern_ || (paint.opacity_ != 255 && paint.operation_ != BlendOperator::CLEAR &&
                           paint.operation_ != BlendOperator::SOURCE &&
                           paint.operation_ != BlendOperator::SOURCE_OVER)) {
        DrawMasked(nullptr, {}, paint);
        return;
    }
    const auto bounds = RasterClip();
    if (bounds.IsEmpty() || paint.opacity_ == 0) {
        return;
    }
    const auto* shape = PathClip();
    if (!shape && !paint.gradient_) {
        Detail::RasterFillRectangle(
            *raster_,
            bounds,
            bounds.left_,
            bounds.top_,
            bounds.right_ - bounds.left_,
            bounds.bottom_ - bounds.top_,
            paint.color_,
            paint.operation_,
            paint.opacity_);
        return;
    }
    Path rectangle;
    if (!shape) {
        rectangle.AddRectangle(
            {double(bounds.left_), double(bounds.top_)},
            bounds.right_ - bounds.left_,
            bounds.bottom_ - bounds.top_);
        shape = &rectangle;
    }
    if (paint.gradient_) {
        std::optional<Affine> mapping;
        if (paint.gradient_->to_user_) {
            mapping = paint.gradient_->to_user_->FollowedBy(GetTransform()).Inverse();
            if (!mapping) {
                return;
            }
        }
        Detail::RasterFill(
            *raster_,
            bounds,
            *shape,
            *paint.gradient_,
            FillRule::WINDING,
            paint.operation_,
            Antialias::GRAY,
            paint.tolerance_,
            paint.opacity_,
            state_.origin_,
            coverage_cache_.get(),
            {},
            mapping ? &*mapping : nullptr);
    } else {
        Detail::RasterFill(
            *raster_,
            bounds,
            *shape,
            paint.color_,
            FillRule::WINDING,
            paint.operation_,
            Antialias::GRAY,
            paint.tolerance_,
            paint.opacity_,
            coverage_cache_.get());
    }
}

/**
 * @brief Applies mask alpha to the source before compositing inside the active clip.
 * @param mask Source image supplying coverage.
 * @param origin Position of the mask in user coordinates.
 * @param paint Source, mask sampling and compositing settings.
 */
void Canvas::DrawMask(const Image& mask, Point origin, const Paint& paint) {
#if defined(XOS_PICASSO_HAS_XPU)
    UseRaster();
#endif
    if (recorder_) [[unlikely]] {
        recorder_->Add(
            {Detail::RecordedOp::MASK, ImageSnapshot(mask, 0).ShareRaster(), paint, origin});
        return;
    }
    DrawMasked(&mask, origin, paint);
}

/**
 * @brief Applies mask and source opacity before the operator and geometric clip.
 * @param mask Optional image alpha or null for a uniform mask.
 * @param origin Mask position in user coordinates.
 * @param paint Source and compositing settings.
 */
void Canvas::DrawMasked(const Image* mask, Point origin, const Paint& paint) {
    auto bounds = RasterClip();
    if (bounds.IsEmpty() || paint.operation_ == BlendOperator::DESTINATION) {
        return;
    }
    const auto                          output = raster_->Pixels();
    std::optional<Detail::ImageSampler> sampler;
    const auto input  = mask ? mask->Pixels() : std::span<const std::uint32_t>{};
    bool       direct = false;
    int        maskX  = 0;
    int        maskY  = 0;
    if (mask) {
        const auto matrix  = RasterTransform();
        const auto inverse = matrix.Inverse();
        if (!inverse) {
            return;
        }
        const auto placement = Affine{.tx_ = origin.x_, .ty_ = origin.y_}.FollowedBy(matrix);
        direct               = IsPixelTranslation(placement);
        if (direct) {
            maskX = static_cast<int>(placement.tx_);
            maskY = static_cast<int>(placement.ty_);
            if (!Detail::IsUnbounded(paint.operation_)) {
                bounds = bounds.Intersect(Detail::ClipRectangle(
                    maskX,
                    maskY,
                    mask->Width(),
                    mask->Height(),
                    raster_->Width(),
                    raster_->Height()));
                if (bounds.IsEmpty()) {
                    return;
                }
            }
        } else {
            sampler.emplace(
                *mask,
                inverse->FollowedBy({.tx_ = -origin.x_, .ty_ = -origin.y_}),
                paint.image_filter_,
                ImageExtend::NONE);
        }
        const std::less<const std::uint32_t*> before;
        if (!input.empty() && before(input.data(), output.data() + output.size()) &&
            before(output.data(), input.data() + input.size())) {
            Image snapshot(mask->Width(), mask->Height());
            mask->CopyTo(snapshot);
            DrawMasked(&snapshot, origin, paint);
            return;
        }
    }
    const auto pattern = paint.pattern_
                             ? paint.pattern_->Sampler(RasterTransform(), paint.image_filter_)
                             : std::nullopt;
    if (paint.pattern_ && !pattern) {
        return;
    }
    std::optional<Affine> mapping;
    if (paint.gradient_ && paint.gradient_->to_user_) {
        mapping = paint.gradient_->to_user_->FollowedBy(GetTransform()).Inverse();
        if (!mapping) {
            return;
        }
    }
    /**
     * @brief Composites covered mask samples with independent geometric clip coverage.
     * @param region Raster-local bounds within the current clip.
     * @param coverage Clip alpha for the region.
     */
    auto shade = [&](Detail::RasterBounds region, unsigned coverage) {
        for (int y = region.top_; y < region.bottom_; ++y) {
            auto row = output.subspan(
                static_cast<std::size_t>(y) * raster_->StridePixels(), raster_->Width());
            for (int x = region.left_; x < region.right_; ++x) {
                const Point sample{x + 0.5, y + 0.5};
                unsigned    alpha = paint.opacity_;
                if (mask) {
                    unsigned maskAlpha = 0;
                    if (direct) {
                        const auto mx = static_cast<std::int64_t>(x) - maskX;
                        const auto my = static_cast<std::int64_t>(y) - maskY;
                        if (mx >= 0 && mx < mask->Width() && my >= 0 && my < mask->Height()) {
                            maskAlpha =
                                input[static_cast<std::size_t>(my) * mask->StridePixels() + mx] >>
                                24;
                        }
                    } else {
                        maskAlpha = sampler->Sample(sample) >> 24;
                    }
                    alpha = (alpha * maskAlpha + 127) / 255;
                }
                const Point root{sample.x_ + state_.origin_.x_, sample.y_ + state_.origin_.y_};
                const auto  source =
                    pattern ? pattern->Sample(sample)
                     : paint.gradient_ ? paint.gradient_->Sample(mapping ? mapping->Map(root) : root)
                                       : paint.color_;
                const auto composed =
                    Detail::CompositeMaskedPixel(row[x], source, alpha, paint.operation_);
                row[x] = coverage == 255 ? composed
                                         : Detail::CompositePixel(
                                               row[x], composed, coverage, BlendOperator::SOURCE);
            }
        }
    };
    if (const auto* clip = PathClip()) {
        Detail::RasterizePath(
            *clip,
            bounds,
            clip->ResolveFillRule(),
            Antialias::GRAY,
            paint.tolerance_,
            &shade,
            [](void* data, Detail::RasterBounds region, unsigned coverage) {
                (*static_cast<decltype(shade)*>(data))(region, coverage);
            },
            coverage_cache_.get());
    } else {
        shade(bounds, 255);
    }
}

/**
 * @brief Restricts the active raster to its exact integer clip when present.
 * @return Visible pixel bounds.
 */
Detail::RasterBounds Canvas::RasterClip() const noexcept {
    const Detail::RasterBounds full{0, 0, raster_->Width(), raster_->Height()};
    if (state_.region_clip_) {
        return full.Intersect(state_.region_clip_->Bounds());
    }
    return state_.rect_clip_ ? full.Intersect(*state_.rect_clip_) : full;
}

/**
 * @brief Returns a clip for geometric intersection only when required.
 * @return Normalized clip path, or null for rectangle-only clipping.
 */
const Path* Canvas::PathClip() const noexcept {
    return state_.rect_clip_ ? nullptr : state_.clip_.get();
}

/**
 * @brief Resolves the incoming clipping geometry in device space.
 * @param path Clipping path in user coordinates.
 * @param rule Fill rule for the incoming path.
 * @param tolerance Curve deviation in device pixels.
 */
void Canvas::Clip(const Path& path, FillRule rule, double tolerance) {
    rule = path.ResolveFillRule(rule);
    if (recorder_) [[unlikely]] {
        Paint clip;
        clip.SetTolerance(tolerance);
        clip.SetFillRule(rule);
        recorder_->Add({Detail::RecordedOp::CLIP_PATH, std::make_shared<const Path>(path), clip});
        return;
    }
    if (!(std::isfinite(tolerance) && tolerance >= 1.0 / 65536.0)) {
        Detail::Fail<std::invalid_argument>("Picasso path tolerance out of range");
    }
    const auto  transform = RasterTransform();
    Path        device;
    const Path* source = &path;
    if (!transform.IsIdentity()) {
        device = TransformPath(path, transform);
        source = &device;
    }

    IntersectClip(*source, rule, tolerance);
}

/**
 * @brief Captures the clipping path using the supplied edge coverage and interior rule.
 * @param path User-space clip.
 * @param paint Clip geometry settings.
 */
void Canvas::Clip(const Path& path, const Paint& paint) {
    if (recorder_) [[unlikely]] {
        recorder_->Add({Detail::RecordedOp::CLIP_PATH, std::make_shared<const Path>(path), paint});
        return;
    }
    if (paint.antialias_ != Antialias::NONE) {
        Clip(path, paint.fill_rule_, paint.tolerance_);
        return;
    }
    const auto  matrix = RasterTransform();
    Path        transformed;
    const Path* device = &path;
    if (!matrix.IsIdentity()) {
        transformed = TransformPath(path, matrix);
        device      = &transformed;
    }

    /*
     * Generate fully covered pixel spans once, before intersecting any
     * existing gray clip. Later draws can use their own antialiasing mode.
     */
    Path pixels;
    Detail::RasterizePath(
        *device,
        RasterClip(),
        path.ResolveFillRule(paint.fill_rule_),
        Antialias::NONE,
        paint.tolerance_,
        &pixels,
        [](void* data, Detail::RasterBounds region, unsigned) {
            static_cast<Path*>(data)->AddRectangle(
                {double(region.left_), double(region.top_)},
                region.right_ - region.left_,
                region.bottom_ - region.top_);
        });
    IntersectClip(pixels, FillRule::WINDING, paint.tolerance_);
}

/**
 * @brief Normalizes a device-space clip once and keeps exact pixel bounds when possible.
 * @param source Device-space path to intersect.
 * @param rule Interior fill rule.
 * @param tolerance Curve tolerance in pixels.
 */
void Canvas::IntersectClip(const Path& source, FillRule rule, double tolerance) {
    /*
     * An integer rectangle needs neither edge intersections nor scan conversion.
     * Keep its normalized path for transitions to geometric clips and saved layers.
     */
    if (state_.region_clip_ && !state_.rect_clip_) {
        if (const auto rect = IntegerClip(source)) {
            SetRegionClip(state_.region_clip_->Intersect(Region(*rect)));
            return;
        }
    }
    if (!state_.clip_ || state_.rect_clip_) {
        if (auto bounds = IntegerClip(source)) {
            if (state_.rect_clip_) {
                bounds = bounds->Intersect(*state_.rect_clip_);
            }
            Path rectangle;
            if (!bounds->IsEmpty()) {
                rectangle.AddRectangle(
                    {double(bounds->left_), double(bounds->top_)},
                    bounds->right_ - bounds->left_,
                    bounds->bottom_ - bounds->top_);
            }
            state_.clip_      = std::make_shared<const Path>(std::move(rectangle));
            state_.rect_clip_ = bounds;
            state_.region_clip_.reset();
            return;
        }
    }

    /*
     * Normalize a general clip with its fill rule so saved states can share it.
     */
    if (state_.clip_) {
        state_.clip_ = std::make_shared<const Path>(CombinePaths(
            source,
            *state_.clip_,
            PathOperation::INTERSECTION,
            rule,
            state_.clip_->ResolveFillRule(),
            tolerance));
    } else {
        state_.clip_ = std::make_shared<const Path>(
            CombinePaths(source, Path{}, PathOperation::UNION, rule, FillRule::WINDING, tolerance));
    }
    state_.rect_clip_ = IntegerClip(*state_.clip_);
    state_.region_clip_.reset();
}

/**
 * @brief Drops the current device-space clip.
 */
void Canvas::ResetClip() {
    if (recorder_) [[unlikely]] {
        recorder_->Add({Detail::RecordedOp::RESET_CLIP});
        return;
    }
    state_.clip_.reset();
    state_.rect_clip_.reset();
    state_.region_clip_.reset();
}

/**
 * @brief Draws an image with an integer blit or affine sampling as appropriate.
 * @param image Source image borrowed until this draw completes.
 * @param origin Upper-left corner in user coordinates.
 * @param paint Image sampling and compositing settings.
 */
void Canvas::DrawImage(const Image& image, Point origin, const Paint& paint) {
#if defined(XOS_PICASSO_HAS_XPU)
    UseRaster();
#endif
    if (recorder_) [[unlikely]] {
        recorder_->Add(
            {Detail::RecordedOp::IMAGE, ImageSnapshot(image, 0).ShareRaster(), paint, origin});
        return;
    }
    if (Detail::IsUnbounded(paint.operation_)) {
        DrawUnbounded(paint, [&](Canvas& target, const Paint& ink, Detail::RasterBounds) {
            target.DrawImage(image, origin, ink);
        });
        return;
    }
    if (paint.opacity_ == 0 || image.Pixels().empty() || std::as_const(*raster_).Pixels().empty()) {
        return;
    }

    /*
     * Sampling must see the original source pixels even when the target is the source.
     */
    const auto                            input  = image.Pixels();
    const auto                            output = raster_->Pixels();
    const std::less<const std::uint32_t*> before;
    if (!output.empty() && before(input.data(), output.data() + output.size()) &&
        before(output.data(), input.data() + input.size())) {
        Image snapshot(image.Width(), image.Height());
        image.CopyTo(snapshot);
        DrawImage(snapshot, origin, paint);
        return;
    }

    /*
     * A pixel-aligned native-size draw uses the direct compositor. Other mappings
     * use the device-space inverse so the source retains its user-space origin.
     */
    const Affine     matrix = RasterTransform();
    const Point      device = matrix.Map(origin);
    constexpr double kMin   = std::numeric_limits<int>::min();
    constexpr double kMax   = std::numeric_limits<int>::max();
    if (PathClip() == nullptr && matrix.xx_ == 1.0 && matrix.yy_ == 1.0 && matrix.xy_ == 0.0 &&
        matrix.yx_ == 0.0 && device.x_ >= kMin && device.x_ <= kMax && device.y_ >= kMin &&
        device.y_ <= kMax && std::floor(device.x_) == device.x_ &&
        std::floor(device.y_) == device.y_) {
        Detail::RasterBlit(
            *raster_,
            RasterClip(),
            image,
            static_cast<int>(device.x_),
            static_cast<int>(device.y_),
            paint.operation_,
            paint.opacity_);
        return;
    }
    const auto inverse = matrix.Inverse();
    if (!inverse) {
        return;
    }
    const Affine samplerTransform = inverse->FollowedBy({.tx_ = -origin.x_, .ty_ = -origin.y_});
    const Detail::ImageSampler sampler(image, samplerTransform, paint.image_filter_);
    Path                       path;
    path.AddRectangle(origin, image.Width(), image.Height());
    DrawGeometry(
        *raster_,
        RasterClip(),
        matrix,
        PathClip(),
        path,
        sampler,
        FillRule::WINDING,
        paint.tolerance_,
        paint.operation_,
        paint.antialias_,
        paint.opacity_);
}

}
