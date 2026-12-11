/**
 * @file binary-rasterizer.cc
 * @brief Scanline winding evaluation with incremental fixed-point edge positions.
 */

#include "binary-rasterizer.h"

#include "flatten.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace XOS::Picasso::Detail {
namespace {

/**
 * @brief Holds the current intersection and one-row increment of a nonhorizontal edge.
 */
struct ScanEdge {
    /**
     * @brief First visible row touched by the edge.
     */
    int first_;

    /**
     * @brief Exclusive last visible row.
     */
    int end_;

    /**
     * @brief Current x intersection in 1/256 pixel units rounded down.
     */
    int x_;

    /**
     * @brief Positive fractional denominator in subpixel units.
     */
    int height_;

    /**
     * @brief Current positive remainder smaller than height.
     */
    int remainder_;

    /**
     * @brief Integral part of the one-row increment in subpixel units.
     */
    std::int64_t step_;

    /**
     * @brief Positive remainder of the one-row increment.
     */
    int fraction_;

    /**
     * @brief Signed winding contribution in increasing x order.
     */
    int winding_;
};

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
 * @brief Converts a validated raster coordinate to 24.8 fixed point.
 * @param value Coordinate in pixels.
 * @return Subpixel position with nearest-even rounding under the default floating-point mode.
 */
int Subpixel(double value) noexcept {
    return static_cast<int>(std::nearbyint(value * 256.0));
}

/**
 * @brief Adds the visible part of a directed segment to the scanline edge list.
 * @param edges Destination edge records.
 * @param from Directed start in raster coordinates.
 * @param to Directed end in raster coordinates.
 * @param clip Visible integer raster bounds.
 * @return Whether this segment is axis-aligned after quantization.
 */
bool AddScanEdge(std::vector<ScanEdge>& edges, Point from, Point to, RasterBounds clip) {
    int        x0      = Subpixel(from.x_);
    int        y0      = Subpixel(from.y_);
    int        x1      = Subpixel(to.x_);
    int        y1      = Subpixel(to.y_);
    const bool aligned = x0 == x1 || y0 == y1;
    const int  winding = y1 > y0 ? 1 : -1;
    if (y0 > y1) {
        std::swap(x0, x1);
        std::swap(y0, y1);
    }
    const int first = std::max(clip.top_, (y0 + 127) >> 8);
    const int end   = std::min(clip.bottom_, (y1 + 127) >> 8);
    if (first >= end) {
        return aligned;
    }
    const int          height      = y1 - y0;
    const std::int64_t dx          = x1 - x0;
    const auto [offset, remainder] = DivideFloor(dx * (first * 256LL + 127 - y0), height);
    const auto [step, fraction]    = DivideFloor(dx * 256, height);
    edges.push_back(
        {first, end, static_cast<int>(x0 + offset), height, remainder, step, fraction, winding});
    return aligned;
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
 */
void RasterizeBinary(
    const Path&    path,
    RasterBounds   clip,
    FillRule       rule,
    double         tolerance,
    void*          data,
    CoverageWriter writer) {
    std::vector<ScanEdge> edges;
    bool                  aligned = true;
    for (const auto& contour : FlattenPath(path, tolerance)) {
        Point previous = contour.points_.back();
        for (const Point point : contour.points_) {
            aligned &= AddScanEdge(edges, previous, point, clip);
            previous = point;
        }
    }
    if (edges.empty()) {
        return;
    }
    std::ranges::sort(edges, {}, &ScanEdge::first_);
    std::vector<ScanEdge*> active;
    auto                   next = edges.begin();
    int                    y    = next->first_;
    while (next != edges.end() || !active.empty()) {
        if (active.empty()) {
            y = next->first_;
        }
        while (next != edges.end() && next->first_ == y) {
            active.push_back(&*next++);
        }
        std::ranges::sort(active, {}, &ScanEdge::x_);
        int  winding = 0;
        int  start   = 0;
        bool open    = false;
        for (auto it = active.begin(); it != active.end(); ++it) {
            auto&     edge = **it;
            const int x    = (edge.x_ + 127) >> 8;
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
                if (it + 1 == active.end() || (((*(it + 1))->x_ + 127) >> 8) > x + !aligned) {
                    const int left  = std::max(start, clip.left_);
                    const int right = std::min(x, clip.right_);
                    if (left < right) {
                        writer(data, {left, y, right, y + 1}, 255);
                    }
                    open = false;
                }
            }
            if (y + 1 < edge.end_) {
                edge.remainder_ += edge.fraction_;
                const bool carry = edge.remainder_ >= edge.height_;
                edge.x_          = static_cast<int>(edge.x_ + edge.step_ + carry);
                if (carry) {
                    edge.remainder_ -= edge.height_;
                }
            }
        }
        ++y;
        std::erase_if(active, [y](const ScanEdge* edge) { return edge->end_ <= y; });
    }
}

}
