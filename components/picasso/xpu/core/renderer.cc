/**
 * @file renderer.cc
 * @brief Converts ordered Picasso geometry into disjoint GPU strips.
 */

#include "renderer.h"
#include "feather.h"
#include "layer-effects.h"
#include "paint-source.h"
#include "../backend/unsupported-operation.h"
#include "../../geometry/region-runs.h"
#include "../../geometry/path-geometry.h"
#include "../../geometry/binary-rasterizer.h"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace XOS::Picasso::Xpu::Detail {

/**
 * @brief Open the device before computing reciprocal dimensions.
 * @param width Physical width.
 * @param height Physical height.
 * @param host Requested API and optional native objects.
 * @throws std::invalid_argument For invalid target settings.
 * @throws std::runtime_error If device creation fails.
 */
Renderer::Renderer(int width, int height, const HostContext& host)
    : Renderer(OpenDevice(width, height, host), width, height) {
}

/**
 * @brief Share pipeline state while keeping geometry caches local to each attachment.
 * @param device Owned device for this target.
 * @param width Positive width in pixels.
 * @param height Positive height in pixels.
 */
Renderer::Renderer(std::unique_ptr<Device> device, int width, int height)
    : width_(width), height_(height), device_(std::move(device)) {
    scale_x_ = 2.0 / width;
    scale_y_ = -2.0 / height;
}

/**
 * @brief Prepare an independent attachment for drawing into a layer crop.
 * @param width Positive width in pixels.
 * @param height Positive height in pixels.
 * @return Reusable child owned by this renderer, or null for unsupported devices.
 * @throws std::runtime_error If the device cannot create its target.
 * @throws std::bad_alloc On allocation failure.
 */
Renderer* Renderer::BeginLayer(int width, int height) {
    /*
     * Clip coordinates and retained geometry depend on the exact layer dimensions.
     * Preserve the previous slot if the replacement cannot be constructed.
     */
    if (!child_ || child_->width_ != width || child_->height_ != height) {
        auto device = device_->CreateLayer(width, height);
        if (!device) {
            return nullptr;
        }
        child_.reset(new Renderer(std::move(device), width, height));
    }
    child_->Clear(0);
    return child_.get();
}

/**
 * @brief Split at contour crossings so fragments blend once per sample.
 * @param path Borrowed user-space outline.
 * @param placement Local to device transform.
 * @param clip Optional winding clip in pixels.
 * @param rule Fill convention.
 * @param smooth Enable coverage ramps.
 * @param tolerance Flattening error in pixels.
 * @param color Premultiplied ARGB source.
 * @param bounds Optional canvas clip for pixel-aligned coverage knots.
 * @param opacity Opacity to fold into the canvas coverage knots.
 * @param region Optional integer clip already in attachment coordinates.
 * @throws std::invalid_argument For invalid geometry.
 * @throws std::length_error For excessive subdivision.
 */
void Renderer::Draw(
    const Path&              path,
    const Affine&            placement,
    const Path*              clip,
    FillRule                 rule,
    bool                     smooth,
    double                   tolerance,
    std::uint32_t            color,
    std::optional<PixelRect> bounds,
    unsigned                 opacity,
    const Region*            region) {
    if (!color) {
        return;
    }

    /*
     * Recent meshes are reusable across translations and color changes. Compare commands
     * by value because a mutable path can keep the same address across edits.
     */
    const auto      commands = path.Commands();
    const PixelRect full{0, 0, width_, height_};
    const bool cacheable = (!bounds || *bounds == full) && !region && !clip && !commands.empty() &&
                           commands.size() <= 256 && std::abs(placement.tx_) <= 16384 &&
                           std::abs(placement.ty_) <= 16384 && placement.xx_ == 1 &&
                           placement.yy_ == 1 && placement.xy_ == 0 && placement.yx_ == 0;
    if (region_pending_) {
        ExpandPlacements();
    }
    if (cacheable) {
        /*
         * Probe the active slot first so runs of identical draws need just one comparison.
         * Expand the previous run before switching to preserve painter order.
         */
        for (std::size_t offset = 0; offset < retained_.size(); ++offset) {
            const auto  index     = (active_ + offset) % retained_.size();
            const auto& candidate = retained_[index];
            if (candidate.opacity_ != opacity || candidate.joined_ != bounds.has_value() ||
                !candidate.Matches(commands, placement, rule, smooth, tolerance, full)) {
                continue;
            }
            if (index != active_) {
                ExpandPlacements();
                active_ = index;
            }
            const auto dx = float((placement.tx_ - candidate.placement_.tx_) * scale_x_);
            const auto dy = float((placement.ty_ - candidate.placement_.ty_) * scale_y_);
            placements_.push_back({dx, dy, color});
            return;
        }
    }
    ExpandPlacements();
    const auto  start = bands_.size();
    Path        mapped;
    const Path* shape = &path;
    if (!placement.IsIdentity()) {
        mapped = TransformPath(path, placement);
        shape  = &mapped;
    }
    if (clip) {
        mapped = Picasso::Detail::ResolveDrawPath(
            *shape, *clip, PathOperation::INTERSECTION, rule, clip->ResolveFillRule(), tolerance);
        shape = &mapped;
        rule  = shape->ResolveFillRule();
    }
    const TriangleStream stream{
        bands_, scale_x_, scale_y_, color, smooth || bounds ? 0.0 : device_->CenterBias()};
    if (bounds) {
        AppendJoinedFeather(
            stream, *shape, rule, tolerance, *bounds, smooth, opacity, workspace_, region);
    } else if (!AppendTriangles(stream, *shape, rule, tolerance, smooth)) {
        return;
    }
    if (bands_.size() == start) {
        return;
    }

    /*
     * Bound retained storage and avoid translation loss for very large world coordinates.
     */
    if (cacheable && bands_.size() - start <= 1024) {
        const auto hull = Picasso::Detail::PathControlHull(*shape);
        /*
         * A clipped mesh may lose spans that a later translation would expose.
         */
        if (bounds && hull.Intersect(full) != hull) {
            return;
        }
        if (hull.left_ >= -16384 && hull.right_ <= 16384 && hull.top_ >= -16384 &&
            hull.bottom_ <= 16384) {
            /*
             * Invalidate the old snapshot before allocations so an exception cannot
             * pair newly copied commands with triangles from an unrelated path.
             */
            auto& entry = retained_[replacement_];
            entry.mesh_.clear();
            entry.commands_.assign(commands.begin(), commands.end());
            entry.mesh_.assign(bands_.begin() + start, bands_.end());
            entry.movable_ =
                !smooth && bounds && Picasso::Detail::CanTranslateBinary(*shape, tolerance)
                    ? hull
                    : PixelRect{};
            entry.placement_ = placement;
            entry.rule_      = rule;
            entry.smooth_    = smooth;
            entry.joined_    = bounds.has_value();
            entry.opacity_   = opacity;
            entry.tolerance_ = tolerance;
            active_          = replacement_;
            replacement_     = (replacement_ + 1) % retained_.size();
            if (start == 0) {
                placements_.push_back({0, 0, color});
                bands_.clear();
            }
        }
    }
}

/**
 * @brief Use a single instance for an axis-aligned rectangle.
 * @param rectangle User coordinates with signed extents.
 * @param transform Axis-aligned mapping.
 * @param smooth Enable fractional edge coverage.
 * @param color Premultiplied ARGB.
 * @param opacity Opacity applied to the rectangle coverage.
 * @throws std::invalid_argument For nonfinite geometry.
 */
void Renderer::DrawRect(
    Rect          rectangle,
    const Affine& transform,
    bool          smooth,
    std::uint32_t color,
    unsigned      opacity) {
    /*
     * Map both endpoints before normalization so mirrored bases remain valid.
     */
    const double x0 = rectangle.x_ * transform.xx_ + transform.tx_;
    const double y0 = rectangle.y_ * transform.yy_ + transform.ty_;
    const double x1 = (rectangle.x_ + rectangle.width_) * transform.xx_ + transform.tx_;
    const double y1 = (rectangle.y_ + rectangle.height_) * transform.yy_ + transform.ty_;
    if (!(std::isfinite(x0) && std::isfinite(y0) && std::isfinite(x1) && std::isfinite(y1))) {
        throw std::invalid_argument("Nonfinite rectangle");
    }

    /*
     * Clip in double precision before reducing to GPU coordinates.
     */
    const auto left   = std::max(0.0, std::min(x0, x1));
    const auto right  = std::min(double(width_), std::max(x0, x1));
    const auto top    = std::max(0.0, std::min(y0, y1));
    const auto bottom = std::min(double(height_), std::max(y0, y1));
    if (right <= left || bottom <= top || !color) {
        return;
    }

    /*
     * An opaque full overwrite also replaces every earlier pending instance.
     */
    if (left == 0 && top == 0 && right == width_ && bottom == height_ && (color >> 24) == 255 &&
        opacity == 255) {
        Clear(color);
        return;
    }

    ExpandPlacements();

    /*
     * Coincident strip ends keep rectangles and general paths in the same batch.
     */
    if (smooth &&
        (left != int(left) || right != int(right) || top != int(top) || bottom != int(bottom))) {
        /*
         * Area integration handles subpixel rectangles whose inset would collapse.
         */
        AppendRectangle(
            bands_, {left, top, right - left, bottom - top}, width_, height_, color, opacity);
        return;
    }
    const float a = float(std::floor(left + 0.5) * scale_x_ - 1);
    const float b = float(std::floor(right + 0.5) * scale_x_ - 1);
    const float c = float(std::floor(top + 0.5) * scale_y_ + 1);
    const float d = float(std::floor(bottom + 0.5) * scale_y_ + 1);
    bands_.push_back({
        {a, b, a, b},
        {c, c, d, d},
        color, opacity * 0x01010101u
    });
}

/**
 * @brief Emit disjoint pixel bands directly as paired triangles.
 * @param region Canonical integer rectangles.
 * @param dx Horizontal device displacement in pixels.
 * @param dy Vertical device displacement in pixels.
 * @param bounds Visible device bounds.
 * @param clip Additional complex mask in device coordinates.
 * @param color Premultiplied source pixel.
 * @param replace Overwrite covered pixels, including fully transparent ones.
 * @throws std::bad_alloc If the batch cannot grow.
 * @throws std::runtime_error On submission failure.
 */
void Renderer::DrawRegion(
    const Region& region,
    int           dx,
    int           dy,
    PixelRect     bounds,
    const Region* clip,
    std::uint32_t color,
    bool          replace) {
    if (region.IsEmpty() || bounds.IsEmpty() || (!replace && !color)) {
        return;
    }
    replace = replace && (color >> 24) != 255;
    if (replace && (region_pending_ || !placements_.empty() || !bands_.empty())) {
        Flush();
    }
    ExpandPlacements();
    /*
     * Large immutable band lists often repeat across frames. Retain the
     * source to prevent allocator address reuse from matching changed data.
     */
    const auto rects  = region.Rectangles();
    const auto box    = region.Bounds();
    const bool retain = bands_.empty() && !replace && !clip && !dx && !dy && rects.size() >= 128 &&
                        rects.size() <= 65536 && bounds.left_ <= box.left_ &&
                        bounds.top_ <= box.top_ && bounds.right_ >= box.right_ &&
                        bounds.bottom_ >= box.bottom_;
    if (retain && rects.data() == cached_region_.Rectangles().data() &&
        region_mesh_.size() == rects.size() && region_mesh_.front().color_ == color) {
        region_pending_ = true;
        return;
    }
    auto& output = retain ? region_mesh_ : bands_;
    if (retain) {
        cached_region_ = {};
        output.clear();
    }
    const TriangleStream stream{output, scale_x_, scale_y_, color};
    if (retain || bands_.empty()) {
        stream.Reserve(std::min<std::size_t>(rects.size(), retain ? 65536 : 1024));
    }
    const auto sx = scale_x_, sy = scale_y_;
    Picasso::Detail::VisitRegionRuns(region, dx, dy, bounds, clip, [&](PixelRect r) {
        const auto a = float(r.left_ * sx - 1), b = float(r.right_ * sx - 1);
        const auto c = float(r.top_ * sy + 1), d = float(r.bottom_ * sy + 1);
        output.push_back({
            {a, b, a, b},
            {c, c, d, d},
            color
        });
    });
    if (retain) {
        cached_region_  = region;
        region_pending_ = true;
        return;
    }
    if (replace && !bands_.empty()) {
        if (bands_.size() > UINT32_MAX / sizeof(Instance)) {
            bands_.clear();
            throw std::length_error("GPU region stream too large");
        }
        try {
            device_->Submit(bands_, clear_, true);
        } catch (...) {
            bands_.clear();
            throw;
        }
        clear_.reset();
        bands_.clear();
    }
}

/**
 * @brief Quantize each source-space stage before the next stage samples it.
 * @param image Original host image, uploaded once before any user transform.
 * @param steps Nonempty filter sequence borrowed from the current paint.
 * @return Final attachment on this renderer's queue, owned by its layer cache.
 * @throws UnsupportedOperation If the device cannot encode the sequence.
 * @throws std::runtime_error On allocation or queue failure.
 */
Device* Renderer::FilterImage(const Image& image, std::span<const LayerEffects> steps) {
    /*
     * Reject the entire sequence before borrowing targets. No clip, paint
     * opacity or final operator belongs to the source-space filter passes.
     */
    for (const auto& step : steps) {
        if (!SupportsEffects(step) || (step.shadow_color_ && !step.content_)) {
            throw UnsupportedOperation("GPU image chain contains an unsupported filter");
        }
    }
    const int width = image.Width(), height = image.Height();
    auto*     first  = BeginLayer(width, height);
    auto*     second = first && steps.size() > 1 ? first->BeginLayer(width, height) : nullptr;
    if (!first || (steps.size() > 1 && !second)) {
        throw UnsupportedOperation("GPU image effect attachment");
    }
    /*
     * Source reads and target writes alternate on the same queue. Each
     * sampled draw submits immediately, so reusing a target needs no readback.
     */
    Device* previous = nullptr;
    for (std::size_t i = 0; i < steps.size(); ++i) {
        auto* target = i % 2 ? second : first;
        target->Clear(0);
        PixelSource source{image, 0, 0, false, &steps[i]};
        source.attachment_ = previous;
        target->DrawSource(
            source,
            {0, 0, width, height},
            nullptr,
            FillRule::WINDING,
            false,
            0.1,
            0xffffffffu,
            false);
        previous = target->device_.get();
    }
    return previous;
}

/**
 * @brief Submit a device-aligned image or mask with optional path coverage.
 * @param source Pixel values borrowed until submission completes on the host.
 * @param bounds Device rectangle for an unshaped draw.
 * @param shape Optional clipped outline in device coordinates.
 * @param rule Interior convention for the outline.
 * @param smooth Generate feather coverage for an outline.
 * @param tolerance Device flatness tolerance.
 * @param color Premultiplied tint, white for unchanged source pixels.
 * @param replace Upload an entire source image without reading old color.
 * @throws std::runtime_error On unsupported shading or submission failure.
 */
void Renderer::DrawSource(
    const PixelSource& source,
    PixelRect          bounds,
    const Path*        shape,
    FillRule           rule,
    bool               smooth,
    double             tolerance,
    std::uint32_t      color,
    bool               replace) {
    if (bounds.IsEmpty() || source.image_.Width() == 0 || source.image_.Height() == 0) {
        return;
    }
    /*
     * A backdrop samples the previous attachment before the new render pass.
     * Commit a pending clear even if no geometry has been issued yet.
     */
    if (region_pending_ || !placements_.empty() || !bands_.empty() ||
        (clear_ && source.layer_ && source.layer_->backdrop_)) {
        Flush();
    }
    if (GetBackend() != Backend::METAL && (replace || !SupportsLayers())) {
        /*
         * Only complete replacement frames can bypass blending and clipping.
         * Older external GLES tables may lack the optional texture procedures.
         */
        if (!replace || shape || source.mask_ || source.x_ || source.y_ ||
            width_ != source.image_.Width() || height_ != source.image_.Height()) {
            throw UnsupportedOperation("GPU image sampling");
        }
        if (device_->Write(source.image_)) {
            clear_.reset();
            return;
        }

        /*
         * Bound transient storage while coalescing equal colors for providers
         * without a native pixel transfer path.
         */
        constexpr std::size_t kBatch = 16384;
        bands_.reserve(kBatch);
        clear_ = 0;
        for (int y = 0; y < height_; ++y) {
            const auto row = source.image_.Row(y);
            const auto c = float(y * scale_y_ + 1), d = float((y + 1) * scale_y_ + 1);
            for (int x = 0; x < width_;) {
                const int  start = x;
                const auto pixel = row[x++];
                while (x < width_ && row[x] == pixel) {
                    ++x;
                }
                if (pixel) {
                    const auto a = float(start * scale_x_ - 1), b = float(x * scale_x_ - 1);
                    bands_.push_back({
                        {a, b, a, b},
                        {c, c, d, d},
                        pixel
                    });
                    if (bands_.size() == kBatch) {
                        Flush();
                    }
                }
            }
        }
        Flush();
        return;
    }
    /*
     * Keep textured geometry out of the solid placement cache. A failed
     * upload must never leave untextured strips in the next solid batch.
     */
    try {
        if (shape) {
            const TriangleStream stream{bands_, scale_x_, scale_y_, color, 0.0};
            AppendJoinedFeather(
                stream,
                *shape,
                rule,
                tolerance,
                bounds,
                smooth,
                255,
                workspace_,
                source.damage_,
                source.dx_,
                source.dy_);
            if (bands_.empty()) {
                return;
            }
        } else {
            const auto a = float(bounds.left_ * scale_x_ - 1),
                       b = float(bounds.right_ * scale_x_ - 1);
            const auto c = float(bounds.top_ * scale_y_ + 1),
                       d = float(bounds.bottom_ * scale_y_ + 1);
            bands_.push_back({
                {a, b, a, b},
                {c, c, d, d},
                color
            });
        }
        /*
         * A native chain encoder consumes the paint directly. Other queues
         * finish the chain before applying the inverse transform or mask tint.
         */
        PixelSource resolved = source;
        if (source.paint_ && !source.paint_->steps_.empty() && !SupportsPaint()) {
            resolved.attachment_ = FilterImage(source.image_, source.paint_->steps_);
        }
        if (!device_->SubmitMesh(bands_, {}, clear_, replace, &resolved)) {
            throw std::runtime_error("Device rejected pixel source");
        }
        clear_.reset();
        bands_.clear();
    } catch (...) {
        bands_.clear();
        throw;
    }
}

/**
 * @brief Resolve translations in paint order for heterogeneous command streams.
 * @throws std::length_error If the expanded stream exceeds the device byte limit.
 */
void Renderer::ExpandPlacements() {
    if (region_pending_) {
        /*
         * Mixed draws consume the cached prefix without copying its strips.
         */
        bands_.swap(region_mesh_);
        cached_region_  = {};
        region_pending_ = false;
    }
    if (placements_.empty()) {
        return;
    }
    constexpr auto kLimit = UINT32_MAX / sizeof(Instance);
    if (bands_.size() > kLimit ||
        placements_.size() > (kLimit - bands_.size()) / retained_[active_].mesh_.size()) {
        throw std::length_error("GPU instance stream too large");
    }
    const auto size = bands_.size() + placements_.size() * retained_[active_].mesh_.size();
    if (size > bands_.capacity()) {
        bands_.reserve(std::max(size, bands_.capacity() * 2));
    }
    for (const auto& placement : placements_) {
        for (auto band : retained_[active_].mesh_) {
            for (int lane = 0; lane < 4; ++lane) {
                band.x_[lane] += placement.x_;
                band.y_[lane] += placement.y_;
            }
            band.color_ = placement.color_;
            bands_.push_back(band);
        }
    }
    placements_.clear();
}

/**
 * @brief Preserve the pending batch until submission succeeds.
 * @throws std::runtime_error On GPU failure.
 */
void Renderer::Flush() {
    if (region_pending_) {
        device_->Submit(region_mesh_, clear_);
        region_pending_ = false;
        clear_.reset();
        return;
    }
    /*
     * The smallest common limit is the 32-bit vertex-buffer byte count.
     */
    if (bands_.size() > UINT32_MAX / sizeof(Instance)) {
        throw std::length_error("GPU instance stream too large");
    }
    if (!placements_.empty() && bands_.empty() &&
        placements_.size() <= UINT32_MAX / retained_[active_].mesh_.size() &&
        device_->SubmitMesh(retained_[active_].mesh_, placements_, clear_)) {
        placements_.clear();
        clear_.reset();
        return;
    }
    ExpandPlacements();
    if (clear_ || !bands_.empty()) {
        device_->Submit(bands_, clear_);
        clear_.reset();
        bands_.clear();
    }
}

}
