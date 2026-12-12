/**
 * @file binary-rasterizer.cc
 * @brief Scanline winding evaluation with incremental fixed-point edge positions.
 */

#include "binary-rasterizer.h"

#include "coverage-workspace.h"
#include "fixed-cubic.h"
#include "flatten.h"
#include "../core/failure.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <vector>

namespace XOS::Picasso::Detail {
namespace {

/**
 * @brief Divides a signed numerator into floor quotient and positive remainder.
 * @param numerator Signed coordinate product in subpixel units.
 * @param denominator Positive edge height.
 * @return Quotient and nonnegative remainder.
 */
std::pair<std::int64_t, int> DivideFloor(std::int64_t numerator, int denominator) noexcept {
    const auto rem = static_cast<int>(numerator % denominator);
    return {numerator / denominator - (rem < 0), rem < 0 ? rem + denominator : rem};
}

/**
 * @brief Collects visible binary crossings and the horizontal extent of their polygon.
 */
class EdgeBuilder {
public:

    /**
     * @brief Borrows storage and the active device clip.
     * @param edges Reusable output records.
     * @param clip Device pixel bounds.
     */
    EdgeBuilder(std::vector<ScanEdge>& edges, RasterBounds clip) noexcept
        : edges_(edges), clip_(clip) {
    }

    /**
     * @brief Intersects the extent of the emitted polygon with the device clip.
     * @return Half-open pixel bounds for final span writes.
     */
    [[nodiscard]] RasterBounds Bounds() const noexcept {
        return {
            std::max(clip_.left_, left_ >> 8),
            clip_.top_,
            std::min(clip_.right_, (right_ + 255) >> 8),
            clip_.bottom_};
    }

    /**
     * @brief Adds the visible portion of one directed segment.
     * @param from Directed start in subpixels.
     * @param to Directed end in subpixels.
     * @return Whether the quantized segment is axis-aligned.
     */
    bool Add(FixedPoint from, FixedPoint to) {
        int        x0 = from.x_, y0 = from.y_;
        int        x1 = to.x_, y1 = to.y_;
        const bool aligned = x0 == x1 || y0 == y1;
        const int  winding = y1 > y0 ? 1 : -1;
        if (y0 > y1) {
            std::swap(x0, x1);
            std::swap(y0, y1);
        }
        if (y0 == y1 || y1 <= std::int64_t(clip_.top_) * 256 ||
            y0 >= std::int64_t(clip_.bottom_) * 256) {
            return aligned;
        }
        /*
         * A sample one subpixel above a half-pixel vertex can extrapolate.
         * Bound writes by the actual polygon, including edges shorter than a row.
         */
        left_           = std::min({left_, x0, x1});
        right_          = std::max({right_, x0, x1});
        const int first = std::max(clip_.top_, (y0 + 127) >> 8);
        const int end   = std::min(clip_.bottom_, (y1 + 127) >> 8);
        if (first >= end) {
            return aligned;
        }
        const int          height      = y1 - y0;
        const std::int64_t dx          = x1 - x0;
        const auto [offset, remainder] = DivideFloor(dx * (first * 256LL + 127 - y0), height);
        /*
         * Two distinct sample rows imply an edge height of at least 257 subpixels.
         * Its one-row horizontal step therefore fits the signed coordinate domain.
         */
        const auto [step, fraction] =
            end - first > 1 ? DivideFloor(dx * 256, height) : std::pair<std::int64_t, int>{};
        edges_.push_back(
            {first,
             end,
             static_cast<int>(x0 + offset),
             height,
             remainder,
             static_cast<int>(step),
             fraction,
             winding});
        return aligned;
    }

private:

    /**
     * @brief Caller-owned edge records for the current draw.
     */
    std::vector<ScanEdge>& edges_;

    /**
     * @brief Device clipping rectangle in pixels.
     */
    RasterBounds clip_;

    /**
     * @brief Smallest horizontal endpoint in subpixel units.
     */
    int left_ = std::numeric_limits<int>::max();

    /**
     * @brief Largest horizontal endpoint in subpixel units.
     */
    int right_ = std::numeric_limits<int>::min();
};

/**
 * @brief Converts closed fill subpaths directly into scan edges, including implicit closures.
 * @param path Validated device geometry.
 * @param clip Device clip.
 * @param tolerance Flattening tolerance in pixels.
 * @param edges Receives nonhorizontal edges intersecting a visible row.
 * @return Whether the complete path is rectilinear on the subpixel grid.
 */
bool BuildScanEdges(const Path& path, RasterBounds clip, double tolerance, EdgeBuilder& edges) {
    const auto commands = path.Commands();
    bool       aligned  = true;
    if (tolerance <= 1.0 / 256.0) {
        /*
         * A sub-grid tolerance needs the continuous evaluator. Quantize only its
         * accepted chords, preserving the requested accuracy until rasterization.
         */
        for (const auto& contour : FlattenPath(path, tolerance)) {
            auto previous = FixedPoint::FromDevice(contour.points_.back());
            for (Point p : contour.points_) {
                const auto next = FixedPoint::FromDevice(p);
                aligned &= edges.Add(previous, next);
                previous = next;
            }
        }
        return aligned;
    }

    FixedPoint   current{}, start{};
    const double squared = (tolerance * 256.0) * (tolerance * 256.0);
    for (const auto& command : commands) {
        switch (command.verb_) {
        case PathVerb::MOVE:
            aligned &= edges.Add(current, start);
            current = start = FixedPoint::FromDevice(command.points_[0]);
            break;
        case PathVerb::LINE: {
            const auto next = FixedPoint::FromDevice(command.points_[0]);
            aligned &= edges.Add(current, next);
            current = next;
            break;
        }
        case PathVerb::CUBIC: {
            const auto b    = FixedPoint::FromDevice(command.points_[0]);
            const auto c    = FixedPoint::FromDevice(command.points_[1]);
            const auto next = FixedPoint::FromDevice(command.points_[2]);
            if (current == b && b == c && c == next) {
                break;
            }
            aligned = false;

            /*
             * An entire curve strictly outside one clip side contributes only
             * its chord's winding. Subdividing it would manufacture extra
             * coincident crossings at the projected edge of the viewport.
             */
            if (std::max({current.x_, b.x_, c.x_, next.x_}) < std::int64_t(clip.left_) * 256 ||
                std::min({current.x_, b.x_, c.x_, next.x_}) > std::int64_t(clip.right_) * 256 ||
                std::max({current.y_, b.y_, c.y_, next.y_}) < std::int64_t(clip.top_) * 256 ||
                std::min({current.y_, b.y_, c.y_, next.y_}) > std::int64_t(clip.bottom_) * 256) {
                edges.Add(current, next);
            } else {
                FlattenFixedCubic(
                    [&](FixedPoint from, FixedPoint to) { edges.Add(from, to); },
                    current,
                    b,
                    c,
                    next,
                    squared,
                    0);
            }
            current = next;
            break;
        }
        case PathVerb::CLOSE:
            aligned &= edges.Add(current, start);
            current = start;
            break;
        }
    }
    return edges.Add(current, start) && aligned;
}

/**
 * @brief Moves a live edge to the next row with an exact fixed-point remainder.
 * @param edge Edge spanning both the current and following row.
 */
void Advance(ScanEdge& edge) noexcept {
    edge.remainder_ += edge.fraction_;
    const bool carry = edge.remainder_ >= edge.height_;
    edge.x_          = static_cast<int>(edge.x_ + edge.step_ + carry);
    if (carry) {
        edge.remainder_ -= edge.height_;
    }
}

/**
 * @brief Emits the single filled interval between two active edges until the next event.
 * @param a First directed edge.
 * @param b Second directed edge.
 * @param y First scan row.
 * @param end Exclusive band end.
 * @param clip Visible pixels.
 * @param data Writer context.
 * @param writer Coverage callback.
 */
void EmitPair(
    ScanEdge&      a,
    ScanEdge&      b,
    int            y,
    int            end,
    RasterBounds   clip,
    void*          data,
    CoverageWriter writer) {
    for (; y < end; ++y) {
        const int left  = std::max(clip.left_, (std::min(a.x_, b.x_) + 127) >> 8);
        const int right = std::min(clip.right_, (std::max(a.x_, b.x_) + 127) >> 8);
        if (left < right) {
            writer(data, {left, y, right, y + 1}, 255);
        }
        if (y + 1 < a.end_) {
            Advance(a);
        }
        if (y + 1 < b.end_) {
            Advance(b);
        }
    }
}

/**
 * @brief Sweeps nonempty edges in activation order and resolves their integer winding.
 * @param edges Nonhorizontal edges, mutated in place for the duration of the draw.
 * @param aligned Whether the input consists of axis-aligned segments.
 * @param clip Device bounds for projecting offscreen crossings.
 * @param visible Polygon bounds for trimming the final spans.
 * @param rule Winding convention of the closed fill.
 * @param data Writer state.
 * @param writer Receives disjoint binary coverage.
 */
void EmitScanEdges(
    std::span<ScanEdge> edges,
    bool                aligned,
    RasterBounds        clip,
    RasterBounds        visible,
    FillRule            rule,
    void*               data,
    CoverageWriter      writer) {
    std::ranges::sort(edges, {}, &ScanEdge::first_);
    /*
     * Most scanlines have two active edges. Keep short lists entirely on the
     * stack, spilling once if a row actually contains more intersecting edges.
     */
    std::array<ScanEdge*, 8> local;
    std::vector<ScanEdge*>   overflow;
    std::span<ScanEdge*>     slots(local);
    std::size_t              count = 0;
    auto                     next  = edges.begin();
    int                      y     = next->first_;
    while (next != edges.end() || count != 0) {
        if (count == 0) {
            y = next->first_;
        }
        while (next != edges.end() && next->first_ == y) {
            if (count == slots.size()) {
                overflow.resize(std::min(edges.size(), count * 2));
                if (count == local.size()) {
                    std::copy_n(local.data(), count, overflow.data());
                }
                slots = overflow;
            }
            slots[count++] = &*next++;
        }
        auto active = slots.first(count);
        if (count == 2) {
            int end = std::min(active[0]->end_, active[1]->end_);
            if (next != edges.end()) {
                end = std::min(end, next->first_);
            }
            EmitPair(*active[0], *active[1], y, end, visible, data, writer);
            y     = end;
            count = 0;
            if (active[0]->end_ > y) {
                slots[count++] = active[0];
            }
            if (active[1]->end_ > y) {
                slots[count++] = active[1];
            }
            continue;
        }
        std::ranges::sort(active, {}, &ScanEdge::x_);
        int  winding = 0;
        int  start   = 0;
        bool open    = false;
        for (auto it = active.begin(); it != active.end(); ++it) {
            auto& edge = **it;
            /*
             * Edges outside the device collapse onto the corresponding clip side.
             * Apply that projection before the one-pixel gap rule so a boundary
             * pixel is treated the same as a gap between interior runs.
             */
            const int x = std::clamp((edge.x_ + 127) >> 8, clip.left_, clip.right_);
            winding += edge.winding_;
            const bool inside = rule == FillRule::WINDING ? winding != 0 : winding % 2 != 0;
            if (!open && inside) {
                start = x;
                open  = true;
            } else if (open && !inside) {
                /*
                 * The monochrome polygon converter joins spans separated by one pixel.
                 * Rectilinear fills use box coverage and retain one-pixel gaps.
                 */
                if (it + 1 == active.end() ||
                    std::clamp(((*(it + 1))->x_ + 127) >> 8, clip.left_, clip.right_) >
                        static_cast<std::int64_t>(x) + !aligned) {
                    const int left  = std::max(start, visible.left_),
                              right = std::min(x, visible.right_);
                    if (left < right) {
                        writer(data, {left, y, right, y + 1}, 255);
                    }
                    open = false;
                }
            }
            if (y + 1 < edge.end_) {
                Advance(edge);
            }
        }
        ++y;
        count = static_cast<std::size_t>(
            std::remove_if(
                active.begin(),
                active.end(),
                [y](const ScanEdge* edge) { return edge->end_ <= y; }) -
            active.begin());
    }
}

}

/**
 * @brief Evaluates the winding at each row sample without constructing vector contours.
 * @param path Filled geometry with implicit closure of open contours.
 * @param clip Raster bounds in device pixels.
 * @param rule Nonzero or even-odd interior rule.
 * @param tolerance Maximum curve-to-chord deviation.
 * @param data Writer context.
 * @param writer Callback for visible binary spans.
 * @param workspace Optional bounded edge storage for repeated canvas draws.
 */
void RasterizeBinary(
    const Path&        path,
    RasterBounds       clip,
    FillRule           rule,
    double             tolerance,
    void*              data,
    CoverageWriter     writer,
    CoverageWorkspace* workspace) {
    std::vector<ScanEdge> edges;
    if (workspace) {
        edges.swap(workspace->edges_);
    }
    const auto commands = path.Commands();
    /*
     * A cubic may yield dozens of scan edges from only one command. Estimate the
     * first contour before writing so its edge records need not be repeatedly moved.
     */
    if (commands.size() > edges.capacity()) {
        edges.reserve(std::max(
            std::min<std::size_t>(commands.size(), 256),
            EstimateContourPoints(commands.subspan(1), commands.front().points_[0], tolerance)));
    }
    EdgeBuilder builder(edges, clip);
    const bool  aligned = BuildScanEdges(path, clip, tolerance, builder);
    if (!edges.empty()) {
        EmitScanEdges(edges, aligned, clip, builder.Bounds(), rule, data, writer);
    }

    /*
     * Return ordinary UI working sets to their owning canvas. A single complex
     * drawing must not permanently increase the resident memory of the renderer.
     */
    constexpr std::size_t kMaxRetainedEdges = 512;
    if (workspace && edges.capacity() <= kMaxRetainedEdges) {
        edges.clear();
        workspace->edges_.swap(edges);
    }
}

}
