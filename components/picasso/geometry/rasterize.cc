/**
 * @file rasterize.cc
 * @brief Rasterizes rectangular and general path coverage into disjoint regions.
 */

#include "rasterize.h"
#include "../core/failure.h"

#include "binary-rasterizer.h"
#include "coverage.h"
#include "coverage-workspace.h"

#if defined(XOS_PICASSO_COVERAGE_CACHE)
#include "coverage-cache.h"
#endif
#include "path-geometry.h"
#if defined(XOS_PICASSO_POLYGON_GROUPS)
#include "polygon-groups.h"
#endif

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <stdexcept>
#include <tuple>
#include <vector>

namespace XOS::Picasso::Detail {

namespace {

/**
 * @brief An interval of pixels with one axis of analytic coverage.
 */
using AxisRun = std::tuple<int, int, double>;

/**
 * @brief Finds the first pixel whose center lies strictly beyond an edge.
 * @param edge Edge position in image pixels.
 * @return Pixel index for center sampling.
 */
int CenterIndex(double edge) noexcept {
    return static_cast<int>(std::floor(edge + 0.5));
}

/**
 * @brief Divides the clipped interval into at most two edge pixels and an interior run.
 * @param begin Continuous lower endpoint.
 * @param end Continuous upper endpoint, at or beyond begin.
 * @return Axis intervals with corresponding fractions of covered pixels.
 */
std::array<AxisRun, 3> SplitAxis(double begin, double end) noexcept {
    const int first = static_cast<int>(std::floor(begin));
    const int last  = static_cast<int>(std::ceil(end)) - 1;
    if (first == last) {
        return {
            {{first, first + 1, end - begin}, {}, {}}
        };
    }
    return {
        {{first, first + 1, first + 1.0 - begin},
         {first + 1, last, 1.0},
         {last, last + 1, end - last}}
    };
}

/**
 * @brief Traverses the Cartesian product of the rectangle's horizontal and vertical runs.
 * @param left Continuous left edge.
 * @param top Continuous top edge.
 * @param right Continuous right edge.
 * @param bottom Continuous bottom edge.
 * @param clip Image bounds in pixel coordinates.
 * @param antialias Coverage sampling mode.
 * @param data User data forwarded to the writer.
 * @param writer Callback that consumes a visible region.
 */
void EmitRectangle(
    double         left,
    double         top,
    double         right,
    double         bottom,
    RasterBounds   clip,
    Antialias      antialias,
    void*          data,
    CoverageWriter writer) {
    left   = std::max(left, static_cast<double>(clip.left_));
    top    = std::max(top, static_cast<double>(clip.top_));
    right  = std::min(right, static_cast<double>(clip.right_));
    bottom = std::min(bottom, static_cast<double>(clip.bottom_));
    if (left >= right || top >= bottom) {
        return;
    }
    /*
     * Whole rectangles are emitted at once. Fractional edges divide into a
     * handful of constant-coverage strips, including the product at each corner.
     */
    if (left == std::floor(left) && top == std::floor(top) && right == std::floor(right) &&
        bottom == std::floor(bottom)) {
        writer(
            data,
            {static_cast<int>(left),
             static_cast<int>(top),
             static_cast<int>(right),
             static_cast<int>(bottom)},
            255);
        return;
    }
    /*
     * The rectangular converter operates on 24.8 boundaries. Quantize the
     * endpoints before multiplying the two axis coverages in subpixel units.
     */
    left   = std::nearbyint(left * 256.0) / 256.0;
    top    = std::nearbyint(top * 256.0) / 256.0;
    right  = std::nearbyint(right * 256.0) / 256.0;
    bottom = std::nearbyint(bottom * 256.0) / 256.0;
    if (left >= right || top >= bottom) {
        return;
    }
    if (antialias == Antialias::NONE) {
        const RasterBounds region{
            CenterIndex(left), CenterIndex(top), CenterIndex(right), CenterIndex(bottom)};
        if (!region.IsEmpty()) {
            writer(data, region, 255);
        }
        return;
    }
    const auto horizontal = SplitAxis(left, right);
    const auto vertical   = SplitAxis(top, bottom);
    for (const auto& [y0, y1, yCoverage] : vertical) {
        for (const auto& [x0, x1, xCoverage] : horizontal) {
            const unsigned mask =
                std::min(255u, static_cast<unsigned>(xCoverage * yCoverage * 256.0));
            if (x0 < x1 && y0 < y1 && mask != 0) {
                writer(data, {x0, y0, x1, y1}, mask);
            }
        }
    }
}

/**
 * @brief Accumulates analytic coverage for each intersected row and merges runs of equal mask.
 * @param spans Trapezoids in ascending band order.
 * @param bounds Visible pixel region encompassing the trapezoids.
 * @param workspace Optional scratch owned by the current canvas.
 * @param data User data forwarded to the writer.
 * @param writer Callback that consumes a visible region.
 */
void EmitGrayCoverage(
    std::span<const Trapezoid> spans,
    RasterBounds               bounds,
    CoverageWorkspace*         workspace,
    void*                      data,
    CoverageWriter             writer) {
    /*
     * Allocate all scanline buffers before writing pixels. Whole interior areas
     * are represented as a prefix sum, with explicit area only on moving edges.
     */
    const auto            count = static_cast<std::size_t>(bounds.right_ - bounds.left_);
    constexpr std::size_t kMaxRetainedWidth = 4096;
    CoverageWorkspace     local;
    auto&                 work = workspace && count <= kMaxRetainedWidth ? *workspace : local;
    work.areas_.assign(count * 2 + 1, 0.0);
    work.touched_.assign(count / 64 + 1, 0);
    auto coverage = std::span(work.areas_).first(count);
    auto deltas   = std::span(work.areas_).subspan(count);
    auto touched  = std::span(work.touched_);
    auto first    = spans.begin();
    for (int y = bounds.top_; y < bounds.bottom_; ++y) {
        while (first != spans.end() && first->bottom_ <= y) {
            ++first;
        }
        auto end = first;
        while (end != spans.end() && end->top_ < y + 1) {
            ++end;
        }
        if (first == end) {
            continue;
        }
        if (first + 1 == end) {
            /*
             * Walk an uninterrupted band together. The last partial row can
             * share pixels with the next band and still needs the accumulator.
             */
            const double stop =
                end == spans.end() ? first->bottom_ : std::min(first->bottom_, end->top_);
            const int limit = std::min(bounds.bottom_, static_cast<int>(std::floor(stop)));
            if (limit > y + 1) {
                EmitTrapezoidRows(*first, y, limit, bounds.left_, bounds.right_, data, writer);
                y = limit - 1;
                continue;
            }
            EmitTrapezoidRow(*first, y, bounds.left_, bounds.right_, data, writer);
            continue;
        }

        if (end - first == 2 && std::ceil(std::max(first->top_right_, first->bottom_right_)) <=
                                    std::min((first + 1)->top_left_, (first + 1)->bottom_left_)) {
            EmitTrapezoidRow(*first, y, bounds.left_, bounds.right_, data, writer);
            EmitTrapezoidRow(*(first + 1), y, bounds.left_, bounds.right_, data, writer);
            continue;
        }

        /*
         * Several bands or intervals can cover one pixel. Combine their areas
         * before quantization to prevent rounding or blending more than once.
         */
        for (auto span = first; span != end; ++span) {
            AccumulateRow(*span, y, bounds.left_, coverage, deltas, touched);
        }

        double   carried  = 0.0;
        unsigned previous = 0;
        int      start    = bounds.left_;
        /*
         * Between two marked columns the prefix sum is constant. Walk the changes
         * in pixel order so edge and interior sums retain their original rounding.
         */
        for (std::size_t block = 0; block < touched.size(); ++block) {
            auto bits      = touched[block];
            touched[block] = 0;
            while (bits != 0) {
                const auto index = block * 64 + std::countr_zero(bits);
                bits &= bits - 1;
                if (index == count) {
                    break;
                }
                carried += deltas[index];
                const unsigned mask = QuantizeCoverage(carried + coverage[index]);
                coverage[index]     = 0.0;
                deltas[index]       = 0.0;
                if (mask != previous) {
                    const int x = bounds.left_ + static_cast<int>(index);
                    if (previous != 0) {
                        writer(data, {start, y, x, y + 1}, previous);
                    }
                    start    = x;
                    previous = mask;
                }
            }
        }
        deltas[count] = 0.0;
        if (previous != 0) {
            writer(data, {start, y, bounds.right_, y + 1}, previous);
        }
    }
}

}

/**
 * @brief Clips the rectangle and emits its constant-coverage regions.
 * @param rect Rectangle in device coordinates.
 * @param clip Raster bounds.
 * @param antialias Coverage sampling mode.
 * @param data User data forwarded to the writer.
 * @param writer Callback that consumes a visible region.
 */
void RasterizeRectangle(
    Rect           rect,
    RasterBounds   clip,
    Antialias      antialias,
    void*          data,
    CoverageWriter writer) {
    const double     x1     = rect.x_ + rect.width_;
    const double     y1     = rect.y_ + rect.height_;
    constexpr double kLimit = 1048576.0;
    if (!(std::abs(rect.x_) <= kLimit && std::abs(rect.y_) <= kLimit && std::abs(x1) <= kLimit &&
          std::abs(y1) <= kLimit)) {
        Detail::Fail<std::invalid_argument>("Picasso rectangle coordinate out of range");
    }
    EmitRectangle(
        std::min(rect.x_, x1),
        std::min(rect.y_, y1),
        std::max(rect.x_, x1),
        std::max(rect.y_, y1),
        clip,
        antialias,
        data,
        writer);
}

/**
 * @brief Resolves path winding and emits visible analytic or binary regions.
 * @param path Geometry in device coordinates.
 * @param clip Raster bounds.
 * @param rule Path fill rule.
 * @param antialias Coverage sampling mode.
 * @param tolerance Maximum cubic control deviation in device units.
 * @param data User data forwarded to the writer.
 * @param writer Callback that consumes a visible region.
 * @param cache Optional cache for exact coverage of recently drawn paths.
 * @param workspace Optional reusable scanline storage for uncached coverage.
 * @param batch Optional consumer replacing individual writer calls on a cache hit.
 */
void RasterizePath(
    const Path&                     path,
    RasterBounds                    clip,
    FillRule                        rule,
    Antialias                       antialias,
    double                          tolerance,
    void*                           data,
    CoverageWriter                  writer,
    [[maybe_unused]] CoverageCache* cache,
    CoverageWorkspace*              workspace,
    [[maybe_unused]] CoverageBatch  batch) {
    /*
     * Preserve path tolerance validation independently of the fast rectangle path.
     */
    if (!std::isfinite(tolerance) || tolerance < 1.0 / 65536.0) {
        Detail::Fail<std::invalid_argument>("Picasso path tolerance out of range");
    }
    if (clip.IsEmpty()) {
        return;
    }
    if (const auto rect = FindPathRectangle(path)) {
        EmitRectangle(
            rect->top_left_,
            rect->top_,
            rect->top_right_,
            rect->bottom_,
            clip,
            antialias,
            data,
            writer);
        return;
    }

#if defined(XOS_PICASSO_COVERAGE_CACHE)
    if (cache != nullptr) {
        cache->Rasterize(path, clip, rule, antialias, tolerance, data, writer, batch);
        return;
    }
#endif

    ScanPath(path, clip, rule, antialias, tolerance, data, writer, workspace);
}

/**
 * @brief Scan a validated nonrectangular fill without repeating cache or rectangle dispatch.
 * @param path Borrowed device-space path.
 * @param clip Nonempty visible pixel range.
 * @param rule Resolved winding convention.
 * @param antialias Binary or analytic coverage.
 * @param tolerance Validated flattening tolerance in device pixels.
 * @param data Caller context valid until the last synchronous write.
 * @param writer Receives disjoint covered regions.
 * @param workspace Optional scratch exclusively borrowed for this scan.
 * @throws std::bad_alloc If the scan buffers cannot grow.
 */
void ScanPath(
    const Path&        path,
    RasterBounds       clip,
    FillRule           rule,
    Antialias          antialias,
    double             tolerance,
    void*              data,
    CoverageWriter     writer,
    CoverageWorkspace* workspace) {
    if (antialias == Antialias::NONE) {
        RasterizeBinary(path, clip, rule, tolerance, data, writer, workspace);
        return;
    }
#if defined(XOS_PICASSO_POLYGON_GROUPS)
    if (TryPolygonGroups(path, clip, rule, tolerance, data, writer)) {
        return;
    }
#endif
    auto spans = Tessellate(
        path, nullptr, PathOperation::UNION, rule, FillRule::WINDING, tolerance, workspace, true);
    const auto bounds = ClipTrapezoids(spans, clip);
    if (!bounds.IsEmpty()) {
        EmitGrayCoverage(spans, bounds, workspace, data, writer);
    }
    if (workspace && spans.capacity() <= 512) {
        spans.clear();
        spans.swap(workspace->spans_);
    }
}

}
