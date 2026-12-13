/**
 * @file coverage.cc
 * @brief Analytic integration of trapezoids against a pixel row.
 */

#include "coverage.h"

#if defined(XOS_PICASSO_POLYGON_GROUPS)
#include "polygon-groups.h"
#endif

#include <algorithm>
#include <array>
#include <cmath>
#include <utility>

namespace XOS::Picasso::Detail {

namespace {

/**
 * @brief Integrates a linear edge's clamped distance from the pixel's left edge.
 * @param a Edge location relative to the pixel's left boundary at one end.
 * @param b Edge location relative to the same boundary at the other end.
 * @return Average clamped distance across the segment.
 */
double IntegrateRamp(double a, double b) noexcept {
    /*
     * Sort the end values so the integral is a linear ramp over a uniform interval.
     * Its support inside the pixel uses the trapezoid rule, followed by a unit plateau.
     */
    const double lower = std::min(a, b);
    const double upper = std::max(a, b);
    if (lower >= 0.0 && upper <= 1.0) {
        return (lower + upper) * 0.5;
    }
    if (upper <= 0.0 || lower >= 1.0) {
        return lower >= 1.0 ? 1.0 : 0.0;
    }
    const double low  = std::max(lower, 0.0);
    const double high = std::min(upper, 1.0);
    return ((high - low) * (low + high) * 0.5 + std::max(upper - 1.0, 0.0)) / (upper - lower);
}

/**
 * @brief Evaluates both linear boundaries at one shared ordinate.
 * @param span Filled trapezoid.
 * @param y Ordinate between its upper and lower endpoints.
 * @return Left and right intersection abscissas.
 */
std::pair<double, double> BoundariesAt(const Trapezoid& span, double y) noexcept {
    if (y == span.top_) {
        return {span.top_left_, span.top_right_};
    }
    if (y == span.bottom_) {
        return {span.bottom_left_, span.bottom_right_};
    }
    const double t = (y - span.top_) / (span.bottom_ - span.top_);
    return {
        std::lerp(span.top_left_, span.bottom_left_, t),
        std::lerp(span.top_right_, span.bottom_right_, t)};
}

/**
 * @brief Integrates the two linear boundaries across a pixel row.
 * @param upper Left and right intersections at the top of the row fragment.
 * @param lower Left and right intersections at its bottom.
 * @param height Vertical coverage of the fragment in pixels.
 * @param left Inclusive clip column.
 * @param right Exclusive clip column.
 * @param write Receives covered intervals and the integrated area per pixel.
 */
void VisitRowAreas(
    std::pair<double, double> upper,
    std::pair<double, double> lower,
    double                    height,
    int                       left,
    int                       right,
    const auto&               write) {
    const auto [leftTop, rightTop]       = upper;
    const auto [leftBottom, rightBottom] = lower;
    const int begin = std::max(left, static_cast<int>(std::floor(std::min(leftTop, leftBottom))));
    const int limit = std::min(right, static_cast<int>(std::ceil(std::max(rightTop, rightBottom))));
    if (begin >= limit) {
        return;
    }
    const double leftMin = std::min(leftTop, leftBottom), leftMax = std::max(leftTop, leftBottom);
    const double rightMin = std::min(rightTop, rightBottom),
                 rightMax = std::max(rightTop, rightBottom);
    const int fullBegin   = std::clamp(static_cast<int>(std::ceil(leftMax)), begin, limit);
    const int fullEnd     = std::clamp(static_cast<int>(std::floor(rightMin)), fullBegin, limit);
    /*
     * Most sides touch at most two adjacent pixels. When the edge columns
     * do not overlap, the area at a crossing is a triangle on one side
     * and the complement of a triangle on the other. Reuse the slope
     * division and leave clipped or overlapping ramps to the general walk.
     */
    if (leftMin >= begin && rightMax <= limit && leftMax <= begin + 2 && rightMin >= limit - 2 &&
        rightMin >= fullBegin) {
        if (fullBegin == begin + 1) {
            write(begin, fullBegin, height * (1.0 - ((leftMin - begin) + (leftMax - begin)) * 0.5));
        } else if (fullBegin == begin + 2) {
            const double a = (begin + 1) - leftMin, b = leftMax - (begin + 1);
            const double factor = 0.5 / (leftMax - leftMin);
            write(begin, begin + 1, height * (a * a * factor));
            write(begin + 1, fullBegin, height * (1.0 - b * b * factor));
        }
        if (fullBegin < fullEnd) {
            write(fullBegin, fullEnd, height);
        }
        if (fullEnd == limit - 1) {
            write(fullEnd, limit, height * ((rightMin - fullEnd) + (rightMax - fullEnd)) * 0.5);
        } else if (fullEnd == limit - 2) {
            const double a = (limit - 1) - rightMin, b = rightMax - (limit - 1);
            const double factor = 0.5 / (rightMax - rightMin);
            write(fullEnd, limit - 1, height * (1.0 - a * a * factor));
            write(limit - 1, limit, height * (b * b * factor));
        }
        return;
    }
    /*
     * A whole interior column separates the two ramps. On its left the right
     * integral is exactly one, and on its right the left integral is zero.
     */
    if (fullBegin < fullEnd) {
        for (int x = begin; x < fullBegin; ++x) {
            write(
                x, x + 1, height * std::max(0.0, 1.0 - IntegrateRamp(leftTop - x, leftBottom - x)));
        }
        write(fullBegin, fullEnd, height);
        for (int x = fullEnd; x < limit; ++x) {
            write(x, x + 1, height * IntegrateRamp(rightTop - x, rightBottom - x));
        }
        return;
    }

    for (int x = begin; x < limit; ++x) {
        const double rightArea = IntegrateRamp(rightTop - x, rightBottom - x);
        const double leftArea  = IntegrateRamp(leftTop - x, leftBottom - x);
        write(x, x + 1, height * std::max(0.0, rightArea - leftArea));
    }
}

/**
 * @brief Emits explicit edge areas and any uniform interior between them.
 * @param span Filled trapezoid intersecting the row.
 * @param y Row origin.
 * @param left Left clip edge.
 * @param right Exclusive right clip edge.
 * @param write Callback receiving an interval and its integrated pixel area.
 */
void VisitAreas(const Trapezoid& span, int y, int left, int right, const auto& write) {
    const double top    = std::max(span.top_, static_cast<double>(y));
    const double bottom = std::min(span.bottom_, static_cast<double>(y + 1));
    if (top < bottom) {
        VisitRowAreas(
            BoundariesAt(span, top), BoundariesAt(span, bottom), bottom - top, left, right, write);
    }
}

}

/**
 * @brief Accumulates a trapezoid's coverage with prefix deltas for uniform intervals.
 * @param span Filled trapezoid intersecting the row.
 * @param y Row origin.
 * @param left Origin of the buffers in image pixels.
 * @param coverage Pixel areas.
 * @param deltas Coverage changes for uniform runs with one trailing sentinel.
 * @param touched Bit mask of columns at which coverage may change on this row.
 */
void AccumulateRow(
    const Trapezoid&         span,
    int                      y,
    int                      left,
    std::span<double>        coverage,
    std::span<double>        deltas,
    std::span<std::uint64_t> touched) noexcept {
    /*
     * Small masks fit a single word including their sentinel column.
     * Keep changes in a register across the entire edge walk.
     */
    std::uint64_t local = 0;
    VisitAreas(
        span,
        y,
        left,
        left + static_cast<int>(coverage.size()),
        [&](int begin, int end, double area) {
            const auto first = static_cast<unsigned>(begin - left);
            const auto last  = static_cast<unsigned>(end - left);
            if (coverage.size() < 64) {
                local |= (std::uint64_t{1} << first) | (std::uint64_t{1} << last);
            } else {
                touched[first / 64] |= std::uint64_t{1} << (first % 64);
                touched[last / 64] |= std::uint64_t{1} << (last % 64);
            }
            if (end == begin + 1) {
                coverage[begin - left] += area;
            } else {
                deltas[begin - left] += area;
                deltas[end - left] -= area;
            }
        });
    if (coverage.size() < 64) {
        touched.front() |= local;
    }
}

/**
 * @brief Paints one trapezoid directly when it is the entire contribution to a row.
 * @param span Filled trapezoid intersecting the row.
 * @param y Row origin.
 * @param left Left clip edge.
 * @param right Exclusive right clip edge.
 * @param data User data forwarded to the writer.
 * @param writer Callback receiving visible pixel regions.
 */
void EmitTrapezoidRow(
    const Trapezoid& span,
    int              y,
    int              left,
    int              right,
    void*            data,
    CoverageWriter   writer) {
    VisitAreas(span, y, left, right, [&](int begin, int end, double area) {
        const unsigned mask = QuantizeCoverage(area);
        if (mask != 0) {
            writer(data, {begin, y, end, y + 1}, mask);
        }
    });
}

/**
 * @brief Reuses each pair of boundary intersections as the top of the next scanline.
 * @param span Only trapezoid contributing to these rows.
 * @param first First visible row, possibly starting partway down the row.
 * @param end Exclusive row limit at or above the bottom boundary.
 * @param left Inclusive clip column.
 * @param right Exclusive clip column.
 * @param data Writer context.
 * @param writer Consumer of disjoint row coverage.
 */
void EmitTrapezoidRows(
    const Trapezoid& span,
    int              first,
    int              end,
    int              left,
    int              right,
    void*            data,
    CoverageWriter   writer) {
    double top   = std::max(span.top_, static_cast<double>(first));
    auto   upper = BoundariesAt(span, top);
    for (int y = first; y < end; ++y) {
        const double bottom = y + 1;
        const auto   lower  = BoundariesAt(span, bottom);
        VisitRowAreas(
            upper, lower, bottom - top, left, right, [&](int begin, int stop, double area) {
                const auto mask = QuantizeCoverage(area);
                if (mask) {
                    writer(data, {begin, y, stop, y + 1}, mask);
                }
            });
        upper = lower;
        top   = bottom;
    }
}

#if defined(XOS_PICASSO_POLYGON_GROUPS)
namespace {

/**
 * @brief Converts a geometric area to a coverage byte away from rounding ties.
 * @param area Signed-edge or trapezoid integral within the pixel.
 * @param result Receives the byte for a well-separated value.
 * @return False near a threshold where another integration order could change the byte.
 */
bool StoreCoverage(double area, std::uint8_t& result) noexcept {
    const double     scaled          = std::clamp(area, 0.0, 1.0) * 255.0;
    const auto       rounded         = static_cast<unsigned>(scaled + 0.5);
    constexpr double kRoundingMargin = 1e-6;
    result                           = static_cast<std::uint8_t>(rounded);
    return std::abs(scaled - rounded) < 0.5 - kRoundingMargin;
}

/**
 * @brief Tests small contours for self-intersection before summing signed edge areas.
 * @param vertices Between three and eight vertices in traversal order.
 * @param clockwise Receives the orientation in device coordinates.
 * @return True when the signed integral equals the area for either fill rule.
 */
bool IsSimpleContour(std::span<const PathCommand> vertices, bool& clockwise) noexcept {
    const auto size = vertices.size();

    /**
     * @brief Evaluates signed twice-area in a coordinate system local to one edge.
     * @param a First endpoint.
     * @param b Second endpoint.
     * @param p Query point.
     * @return Positive or negative according to the side of the edge.
     */
    const auto side = [](Point a, Point b, Point p) {
        return (b.x_ - a.x_) * (p.y_ - a.y_) - (b.y_ - a.y_) * (p.x_ - a.x_);
    };
    double     area   = 0.0;
    const auto origin = vertices.front().points_[0];
    for (std::size_t i = 2; i < size; ++i) {
        area += side(origin, vertices[i - 1].points_[0], vertices[i].points_[0]);
    }
    if (std::abs(area) < 1e-10) {
        return false;
    }
    clockwise = area > 0.0;

    /**
     * @brief Checks that both endpoints lie strictly on the same side of a line.
     * @param x Signed twice-area for the first endpoint.
     * @param y Signed twice-area for the second endpoint.
     * @return True when the signs agree with clearance for roundoff.
     */
    const auto sameSide = [](double x, double y) {
        return (x > 1e-10 && y > 1e-10) || (x < -1e-10 && y < -1e-10);
    };

    /*
     * Nonadjacent edges must not cross or touch. Their bounding boxes reject
     * most pairs before either orientation predicate is needed.
     */
    for (std::size_t i = 0; i < size; ++i) {
        const auto a = vertices[i].points_[0], b = vertices[i + 1 == size ? 0 : i + 1].points_[0];
        const auto end = i == 0 ? size - 1 : size;
        for (std::size_t j = i + 2; j < end; ++j) {
            const auto c = vertices[j].points_[0],
                       d = vertices[j + 1 == size ? 0 : j + 1].points_[0];
            if (std::min(a.x_, b.x_) > std::max(c.x_, d.x_) ||
                std::min(c.x_, d.x_) > std::max(a.x_, b.x_) ||
                std::min(a.y_, b.y_) > std::max(c.y_, d.y_) ||
                std::min(c.y_, d.y_) > std::max(a.y_, b.y_)) {
                continue;
            }
            if (!sameSide(side(a, b, c), side(a, b, d)) &&
                !sameSide(side(c, d, a), side(c, d, b))) {
                return false;
            }
        }
    }
    return true;
}

}

/**
 * @brief Integrates each edge of a simple contour once per intersected row.
 * @param vertices Ordered boundary excluding the close verb.
 * @param bounds Visible pixel bounds.
 * @param mask Destination tile with one coverage byte per pixel.
 * @return True for a simple contour whose bytes can be resolved independently.
 */
bool TrySimpleMask(
    std::span<const PathCommand> vertices,
    RasterBounds                 bounds,
    std::span<std::uint8_t>      mask) {
    constexpr std::size_t kMaxPixels = 192;
    bool                  clockwise  = false;
    if (vertices.size() < 3 || vertices.size() > 8 || mask.size() > kMaxPixels ||
        !IsSimpleContour(vertices, clockwise)) {
        return false;
    }

    /*
     * Integrate the indicator of the polygon using its oriented boundary. Each
     * nonhorizontal edge adds or subtracts its area to the left of the edge.
     */
    std::array<double, kMaxPixels> areas;
    std::fill_n(areas.begin(), mask.size(), 0.0);
    const int width    = bounds.right_ - bounds.left_;
    Point     previous = vertices.back().points_[0];
    for (const auto& vertex : vertices) {
        Point top = previous, bottom = vertex.points_[0];
        previous = bottom;
        if (top.y_ == bottom.y_) {
            continue;
        }
        const bool downward = top.y_ < bottom.y_;
        if (!downward) {
            std::swap(top, bottom);
        }
        const double slope = (bottom.x_ - top.x_) / (bottom.y_ - top.y_);
        if (!std::isfinite(slope)) {
            return false;
        }
        const int first = std::max(bounds.top_, static_cast<int>(std::floor(top.y_)));
        const int last  = std::min(bounds.bottom_, static_cast<int>(std::ceil(bottom.y_)));
        if (first >= last) {
            continue;
        }
        double y0 = std::max(top.y_, static_cast<double>(first));
        double x0 = y0 == top.y_ ? top.x_ : top.x_ + (y0 - top.y_) * slope;
        for (int y = first; y < last; ++y) {
            const double y1     = std::min(bottom.y_, static_cast<double>(y + 1));
            const double x1     = y1 == bottom.y_ ? bottom.x_ : top.x_ + (y1 - top.y_) * slope;
            const double height = downward == clockwise ? y1 - y0 : y0 - y1;
            const int    full   = std::clamp(
                static_cast<int>(std::floor(std::min(x0, x1))), bounds.left_, bounds.right_);
            const int stop = std::min(static_cast<int>(std::ceil(std::max(x0, x1))), bounds.right_);
            double*   row  = areas.data() + (y - bounds.top_) * width;
            for (int x = bounds.left_; x < full; ++x) {
                row[x - bounds.left_] += height;
            }
            for (int x = full; x < stop; ++x) {
                row[x - bounds.left_] += height * IntegrateRamp(x0 - x, x1 - x);
            }
            x0 = x1;
            y0 = y1;
        }
    }

    /*
     * Independent byte conversion allows the compiler to vectorize both the
     * mask stores and the check for uncertain boundary pixels.
     */
    unsigned uncertain = 0;
    for (std::size_t i = 0; i < mask.size(); ++i) {
        uncertain |= !StoreCoverage(areas[i], mask[i]);
    }
    return uncertain == 0;
}

/**
 * @brief Integrates a compact polygon group into a tightly packed coverage mask.
 * @param spans Interior trapezoids in ascending band order.
 * @param bounds Visible bounds, at most kPolygonTileSize pixels on each axis.
 * @param mask Receives one byte of analytic area per pixel in row-major order.
 * @return False if changing the integration order could affect byte rounding.
 */
bool MakePolygonMask(
    std::span<const Trapezoid> spans,
    RasterBounds               bounds,
    std::span<std::uint8_t>    mask) {
    const int width = bounds.right_ - bounds.left_;
    for (int y = bounds.top_; y < bounds.bottom_; ++y) {
        std::array<double, kPolygonTileSize>     edges;
        std::array<double, kPolygonTileSize + 1> deltas;
        std::fill_n(edges.begin(), width, 0.0);
        std::fill_n(deltas.begin(), width + 1, 0.0);
        for (const auto& span : spans) {
            if (span.bottom_ <= y || span.top_ >= y + 1) {
                continue;
            }

            /**
             * @brief Adds an edge integral or a uniform interval to the row.
             * @param begin First covered column.
             * @param end Exclusive last column.
             * @param area Integrated coverage of each pixel in the interval.
             */
            VisitAreas(span, y, bounds.left_, bounds.right_, [&](int begin, int end, double area) {
                if (end == begin + 1) {
                    edges[begin - bounds.left_] += area;
                } else {
                    deltas[begin - bounds.left_] += area;
                    deltas[end - bounds.left_] -= area;
                }
            });
        }

        /*
         * Distant contours can subdivide the same edge at additional heights in
         * the global sweep. Retain that evaluation order near half-byte ties.
         */
        double carried = 0.0;
        for (int x = 0; x < width; ++x) {
            carried += deltas[x];
            if (!StoreCoverage(edges[x] + carried, mask[x])) {
                return false;
            }
        }
        mask = mask.subspan(width);
    }
    return true;
}
#endif

}
