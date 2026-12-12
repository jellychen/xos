/**
 * @file renderer.cc
 * @brief Converts ordered Picasso geometry into disjoint GPU strips.
 */

#include "renderer.h"
#include "../geometry/feather.h"
#include "../geometry/triangle-stream.h"
#include "../../geometry/convex-turn.h"
#include "../../geometry/flatten.h"
#include "../../geometry/path-geometry.h"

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
    : width_(width), height_(height), device_(OpenDevice(width, height, host)) {
    scale_x_ = 2.0 / width;
    scale_y_ = -2.0 / height;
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
 * @throws std::invalid_argument For invalid geometry.
 * @throws std::length_error For excessive subdivision.
 */
void Renderer::Draw(
    const Path&   path,
    const Affine& placement,
    const Path*   clip,
    FillRule      rule,
    bool          smooth,
    double        tolerance,
    std::uint32_t color) {
    if (!color) {
        return;
    }

    /*
     * The last mesh is reusable across translations and color changes. Compare commands
     * by value because a mutable path can keep the same address across edits.
     */
    const auto commands  = path.Commands();
    const bool cacheable = !clip && !commands.empty() && commands.size() <= 256 &&
                           std::abs(placement.tx_) <= 16384 && std::abs(placement.ty_) <= 16384 &&
                           placement.xx_ == 1 && placement.yy_ == 1 && placement.xy_ == 0 &&
                           placement.yx_ == 0;
    if (cacheable && !mesh_.empty() && tolerance_ == tolerance && smooth_ == smooth &&
        rule_ == rule && std::ranges::equal(commands, commands_)) {
        const auto dx = float((placement.tx_ - placement_.tx_) * scale_x_);
        const auto dy = float((placement.ty_ - placement_.ty_) * scale_y_);
        placements_.push_back({dx, dy, color});
        return;
    }
    ExpandPlacements();
    const auto  start = bands_.size();
    Path        mapped;
    const Path* shape = &path;
    if (!placement.IsIdentity()) {
        mapped = TransformPath(path, placement);
        shape  = &mapped;
    }
    if (smooth) {
        if (clip) {
            mapped = shape->Combine(
                *clip, PathOperation::INTERSECTION, rule, clip->ResolveFillRule(), tolerance);
            shape = &mapped;
            rule  = shape->ResolveFillRule();
        }
        if (!AppendFeather(bands_, *shape, rule, width_, height_, color, tolerance)) {
            return;
        }
    } else {
        const TriangleStream                  stream{bands_, scale_x_, scale_y_, color};
        std::vector<Picasso::Detail::Contour> contours;
        bool                                  emitted = false;
        /*
         * A single convex ring has no internal winding transitions. Pair its triangles
         * directly instead of splitting both sides at every distinct scan level.
         */
        if (!clip) {
            contours = Picasso::Detail::FlattenPath(*shape, tolerance);
            if (contours.size() == 1) {
                auto points = std::span<const Point>(contours.front().points_);
                if (points.size() > 1 && points.front().x_ == points.back().x_ &&
                    points.front().y_ == points.back().y_) {
                    points = points.first(points.size() - 1);
                }
                if (Picasso::Detail::ConvexTurn(points, true)) {
                    stream.Fan(points);
                    emitted = true;
                }
            }
        }
        if (!emitted) {
            const auto spans = clip ? Picasso::Detail::Tessellate(
                                          *shape,
                                          clip,
                                          PathOperation::INTERSECTION,
                                          rule,
                                          clip->ResolveFillRule(),
                                          tolerance)
                                    : Picasso::Detail::TessellateContours(contours, rule);
            /*
             * Each monotone span contributes two triangles sharing their diagonal.
             */
            for (const auto& span : spans) {
                stream.Emit(
                    {span.top_left_, span.top_},
                    {span.top_right_, span.top_},
                    {span.bottom_left_, span.bottom_},
                    {span.bottom_right_, span.bottom_},
                    0xffffffffu);
            }
        }
    }

    /*
     * Bound retained storage and avoid translation loss for very large world coordinates.
     */
    if (cacheable && bands_.size() - start <= 1024) {
        const auto hull = Picasso::Detail::PathControlHull(path);
        if (hull.left_ >= -16384 && hull.right_ <= 16384 && hull.top_ >= -16384 &&
            hull.bottom_ <= 16384) {
            mesh_.clear();
            commands_.assign(commands.begin(), commands.end());
            mesh_.assign(bands_.begin() + start, bands_.end());
            placement_ = placement;
            rule_      = rule;
            smooth_    = smooth;
            tolerance_ = tolerance;
            if (start == 0 && !mesh_.empty()) {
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
 * @throws std::invalid_argument For nonfinite geometry.
 */
void Renderer::DrawRect(Rect rectangle, const Affine& transform, bool smooth, std::uint32_t color) {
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
    if (left == 0 && top == 0 && right == width_ && bottom == height_ && (color >> 24) == 255) {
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
        AppendRectangle(bands_, {left, top, right - left, bottom - top}, width_, height_, color);
        return;
    }
    const float a = float(std::floor(left + 0.5) * scale_x_ - 1);
    const float b = float(std::floor(right + 0.5) * scale_x_ - 1);
    const float c = float(std::floor(top + 0.5) * scale_y_ + 1);
    const float d = float(std::floor(bottom + 0.5) * scale_y_ + 1);
    bands_.push_back({
        {a, b, a, b},
        {c, c, d, d},
        color
    });
}

/**
 * @brief Resolve translations in paint order for heterogeneous command streams.
 * @throws std::length_error If the expanded stream exceeds the device byte limit.
 */
void Renderer::ExpandPlacements() {
    if (placements_.empty()) {
        return;
    }
    constexpr auto kLimit = UINT32_MAX / sizeof(Instance);
    if (bands_.size() > kLimit || placements_.size() > (kLimit - bands_.size()) / mesh_.size()) {
        throw std::length_error("GPU instance stream too large");
    }
    const auto size = bands_.size() + placements_.size() * mesh_.size();
    if (size > bands_.capacity()) {
        bands_.reserve(std::max(size, bands_.capacity() * 2));
    }
    for (const auto& placement : placements_) {
        for (auto band : mesh_) {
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
    /*
     * The smallest common limit is the 32-bit vertex-buffer byte count.
     */
    if (bands_.size() > UINT32_MAX / sizeof(Instance)) {
        throw std::length_error("GPU instance stream too large");
    }
    if (!placements_.empty() && bands_.empty() && placements_.size() <= UINT32_MAX / mesh_.size() &&
        device_->SubmitMesh(mesh_, placements_, clear_)) {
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
