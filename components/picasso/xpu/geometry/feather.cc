/**
 * @file feather.cc
 * @brief Builds a one-pixel coverage ramp around winding interiors.
 */

#include "feather.h"
#include "triangle-stream.h"
#include "../../core/composite.h"
#include "../../geometry/flatten.h"
#include "../../geometry/convex-turn.h"
#include "../../geometry/path-geometry.h"
#include "../../geometry/rasterize.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace XOS::Picasso::Xpu::Detail {

namespace {

using Picasso::Point;

/**
 * @brief Compute the oriented area of two directed edges.
 * @param a Start of first edge.
 * @param b End of first edge.
 * @param p Test point.
 * @return Signed double area.
 */
double Side(Point a, Point b, Point p) noexcept {
    return (b.x_ - a.x_) * (p.y_ - a.y_) - (b.y_ - a.y_) * (p.x_ - a.x_);
}

/**
 * @brief Find a unit normal pointing into a positive contour.
 * @param a First endpoint.
 * @param b Distinct second endpoint.
 * @return Inward normal.
 */
Point Normal(Point a, Point b) noexcept {
    /*
     * Normalize after flattening in device space to keep the ramp one pixel wide.
     */
    const double dx     = b.x_ - a.x_;
    const double dy     = b.y_ - a.y_;
    const double length = std::hypot(dx, dy);
    return {-dy / length, dx / length};
}

/**
 * @brief Emit one run of constant coverage.
 * @param data Live TriangleStream context for this synchronous sweep.
 * @param region Half-open pixel coordinates.
 * @param coverage Quantized pixel area from zero to 255.
 * @throws std::bad_alloc On stream growth failure.
 */
void EmitRun(void* data, Picasso::PixelRect region, unsigned coverage) {
    /*
     * Scale every channel equally to preserve premultiplication.
     */
    auto&       runs = *static_cast<TriangleStream*>(data);
    const float a    = float(region.left_ * runs.sx_ - 1);
    const float b    = float(region.right_ * runs.sx_ - 1);
    const float c    = float(region.top_ * runs.sy_ + 1);
    const float d    = float(region.bottom_ * runs.sy_ + 1);
    runs.output_.push_back({
        {a, b, a, b},
        {c, c, d, d},
        Picasso::Detail::ScalePixel(runs.color_, coverage)
    });
}

/**
 * @brief Compute mitered half-pixel offsets with the filled side on the left.
 * @param points Distinct consecutive points in device space.
 * @param inner Inset corners for the opaque mesh.
 * @param outer Outset corners for transparent coverage.
 * @return False on a sharp cusp or a collapsed strip.
 */
bool Offset(
    std::span<const Point> points,
    std::span<Point>       inner,
    std::span<Point>       outer) noexcept {
    const auto count = points.size();

    /*
     * Each offset vertex solves both adjacent half-pixel plane equations.
     */
    for (std::size_t i = 0; i < count; ++i) {
        const auto a = points[(i + count - 1) % count];
        const auto b = points[i];
        const auto c = points[(i + 1) % count];
        if ((a.x_ == b.x_ && a.y_ == b.y_) || (b.x_ == c.x_ && b.y_ == c.y_)) {
            return false;
        }
        const auto   u       = Normal(a, b);
        const auto   v       = Normal(b, c);
        const double divisor = 1 + u.x_ * v.x_ + u.y_ * v.y_;
        if (divisor < 0.125) {
            return false;
        }

        /*
         * Limit miters before converting the shared corners to float.
         */
        const Point delta{0.5 * (u.x_ + v.x_) / divisor, 0.5 * (u.y_ + v.y_) / divisor};
        inner[i] = {b.x_ + delta.x_, b.y_ + delta.y_};
        outer[i] = {b.x_ - delta.x_, b.y_ - delta.y_};
    }

    /*
     * Never allow an offset to reverse a short edge or exceed Picasso's coordinate domain.
     */
    for (const auto ring : {inner, outer}) {
        for (std::size_t i = 0; i < count; ++i) {
            const auto j = (i + 1) % count;
            if (std::abs(ring[i].x_) > 1048576 || std::abs(ring[i].y_) > 1048576 ||
                (ring[j].x_ - ring[i].x_) * (points[j].x_ - points[i].x_) +
                        (ring[j].y_ - ring[i].y_) * (points[j].y_ - points[i].y_) <=
                    0) {
                return false;
            }
        }
    }
    return true;
}

/**
 * @brief Clockwise strip perimeter starting at its two opaque vertices.
 */
using Strip = std::array<Point, 4>;

/**
 * @brief Test the separating axes supplied by one convex quadrilateral.
 * @param a Clockwise perimeter.
 * @param b Candidate overlapping perimeter.
 * @return True when the two strips have disjoint interiors.
 */
bool Separated(const Strip& a, const Strip& b) noexcept {
    for (unsigned i = 0; i < 4; ++i) {
        const auto p = a[i], q = a[(i + 1) % 4];
        if (std::ranges::all_of(b, [&](Point v) { return Side(p, q, v) >= -1e-10; })) {
            return true;
        }
    }
    return false;
}

/**
 * @brief Sweep bounding intervals before testing nonadjacent ramp intersections.
 * @param strips Convex edge perimeters from all contours, including holes.
 * @return True when each sample belongs to at most one ramp interior.
 * @throws std::bad_alloc If the sweep cannot allocate event storage.
 */
bool Disjoint(std::span<const Strip> strips) {
    /*
     * Keep indices stable so sorting never changes contour order or winding.
     */
    std::vector<std::size_t>           order;
    std::vector<std::array<double, 4>> bounds;
    order.reserve(strips.size());
    bounds.reserve(strips.size());
    for (const auto& strip : strips) {
        const auto x = std::ranges::minmax_element(strip, {}, &Point::x_);
        const auto y = std::ranges::minmax_element(strip, {}, &Point::y_);
        order.push_back(bounds.size());
        bounds.push_back({x.min->x_, x.max->x_, y.min->y_, y.max->y_});
    }
    std::ranges::sort(order, {}, [&](std::size_t i) { return bounds[i][0]; });

    /*
     * Only strips starting before the current right edge can share positive area.
     */
    for (std::size_t i = 0; i < order.size(); ++i) {
        const auto a = order[i];
        for (std::size_t j = i + 1; j < order.size(); ++j) {
            const auto b = order[j];
            if (bounds[b][0] >= bounds[a][1]) {
                break;
            }
            if (bounds[b][2] >= bounds[a][3] || bounds[a][2] >= bounds[b][3]) {
                continue;
            }
            if (!Separated(strips[a], strips[b]) && !Separated(strips[b], strips[a])) {
                return false;
            }
        }
    }
    return true;
}

/**
 * @brief Use a fan only when every edge supports the entire polygon.
 * @param points Flattened device contour.
 * @param runs Device mapping and destination.
 * @return True when the complete mesh was emitted.
 * @throws std::bad_alloc On geometry allocation failure.
 */
bool TryConvex(std::vector<Point>& points, TriangleStream& runs) {
    if (points.size() > 1 && points.front().x_ == points.back().x_ &&
        points.front().y_ == points.back().y_) {
        points.pop_back();
    }
    const auto count = points.size();
    if (count < 3) {
        return false;
    }
    const int orientation = Picasso::Detail::ConvexTurn(points, true);
    if (!orientation) {
        return false;
    }
    if (orientation < 0) {
        std::reverse(points.begin(), points.end());
    }
    /*
     * Keep small contours on the stack and use one contiguous allocation for larger rings.
     */
    std::array<Point, 192> local;
    std::vector<Point>     storage;
    if (count > local.size() / 2) {
        storage.resize(2 * count);
    }
    auto*                  buffer = storage.empty() ? local.data() : storage.data();
    const std::span<Point> inner(buffer, count), outer(buffer + count, count);
    if (!Offset(points, inner, outer)) {
        return false;
    }

    /*
     * Two adjacent fan triangles fit in a single four-vertex strip.
     */
    runs.output_.reserve(runs.output_.size() + count + (count - 1) / 2);
    runs.Fan(inner);
    for (std::size_t i = 0; i < count; ++i) {
        const auto j = (i + 1) % count;
        runs.Emit(inner[i], inner[j], outer[i], outer[j], 0x0000ffffu);
    }
    return true;
}

/**
 * @brief Dissolve internal sweep edges and offset concavities and holes together.
 * @param contours Flattened device contours.
 * @param rule Input winding rule.
 * @param tolerance Maximum curve error in pixels.
 * @param runs Borrowed output context.
 * @return False for a folded or overlapping ramp requiring joint integration.
 * @throws std::length_error For excessive subdivision.
 */
bool TryBoundary(
    std::span<const Picasso::Detail::Contour> contours,
    FillRule                                  rule,
    double                                    tolerance,
    TriangleStream&                           runs) {
    /*
     * The sweep orients holes opposite to exteriors and removes all interior edges.
     */
    const auto         spans    = Picasso::Detail::TessellateContours(contours, rule);
    const auto         boundary = Picasso::Detail::BoundaryPath(spans);
    std::vector<Strip> strips;
    std::vector<Picasso::Detail::Contour> inset;
    bool                                  axial = true;
    for (const auto& contour : Picasso::Detail::FlattenPath(boundary, tolerance)) {
        const auto& points = contour.points_;
        const auto  count  = points.size();
        if (count < 3 || strips.size() + count > 4096) {
            return false;
        }
        std::vector<Point> inner(count), outer(count);
        if (!Offset(points, inner, outer)) {
            return false;
        }

        for (std::size_t i = 0; i < count; ++i) {
            const auto j = (i + 1) % count;
            axial &= points[i].x_ == points[j].x_ || points[i].y_ == points[j].y_;
            strips.push_back({inner[i], inner[j], outer[j], outer[i]});
        }
        inset.push_back({std::move(inner), true});
    }

    /*
     * Rectilinear corners need a product of two coverages, which a linear
     * ramp cannot represent. Exact area runs avoid excess corner opacity.
     */
    if (axial || !Disjoint(strips)) {
        return false;
    }

    /*
     * Fill the inset once and interpolate from full to zero across each exposed edge.
     */
    const auto solid = Picasso::Detail::TessellateContours(inset, FillRule::WINDING);
    for (const auto& span : solid) {
        runs.Emit(
            {span.top_left_, span.top_},
            {span.top_right_, span.top_},
            {span.bottom_left_, span.bottom_},
            {span.bottom_right_, span.bottom_},
            0xffffffffu);
    }

    /*
     * Match every inset scan band. A long feather edge opposite two shorter
     * interior edges creates a T-junction after hardware subpixel rounding.
     */
    std::vector<double> levels;
    levels.reserve(strips.size());
    for (const auto& strip : strips) {
        levels.push_back(strip[0].y_);
    }
    std::sort(levels.begin(), levels.end());
    levels.erase(std::unique(levels.begin(), levels.end()), levels.end());
    for (const auto& strip : strips) {
        const bool up = strip[0].y_ > strip[1].y_;
        const auto a = strip[up ? 1 : 0], b = strip[up ? 0 : 1];
        const auto c = strip[up ? 2 : 3], d = strip[up ? 3 : 2];
        auto       inside = a, outside = c;
        for (auto it = std::upper_bound(levels.begin(), levels.end(), a.y_);
             it != levels.end() && *it < b.y_;
             ++it) {
            const auto  t = (*it - a.y_) / (b.y_ - a.y_);
            const Point nextInside{std::lerp(a.x_, b.x_, t), *it};
            const Point nextOutside{std::lerp(c.x_, d.x_, t), std::lerp(c.y_, d.y_, t)};
            runs.Emit(inside, nextInside, outside, nextOutside, 0x0000ffffu);
            inside  = nextInside;
            outside = nextOutside;
        }
        runs.Emit(inside, b, outside, d, 0x0000ffffu);
    }
    return true;
}

}

/**
 * @brief Integrate fractional edges without allocating a path.
 * @param output Painter-ordered strips.
 * @param bounds Rectangle in device pixels.
 * @param width Physical width.
 * @param height Physical height.
 * @param color Premultiplied ARGB.
 * @throws std::bad_alloc On stream growth failure.
 */
void AppendRectangle(
    std::vector<Instance>& output,
    Picasso::Rect          bounds,
    int                    width,
    int                    height,
    std::uint32_t          color) {
    TriangleStream runs{output, 2.0 / width, -2.0 / height, color};
    Picasso::Detail::RasterizeRectangle(
        bounds, {0, 0, width, height}, Picasso::Antialias::GRAY, &runs, EmitRun);
}

/**
 * @brief Use hardware interpolation for simple contours and exact area runs for unsafe offsets.
 * @param output Ordered instance stream.
 * @param path Device contours.
 * @param rule Interior selection.
 * @param width Target width in pixels.
 * @param height Target height in pixels.
 * @param color Premultiplied ARGB.
 * @param tolerance Curve error in device pixels.
 * @return True when the mesh is independent of the pixel grid and viewport.
 * @throws std::length_error For excessive subdivision.
 */
bool AppendFeather(
    std::vector<Instance>& output,
    const Picasso::Path&   path,
    Picasso::FillRule      rule,
    int                    width,
    int                    height,
    std::uint32_t          color,
    double                 tolerance) {
    /*
     * Concavities and holes require joint coverage accumulation before source-over.
     */
    TriangleStream runs{output, 2.0 / width, -2.0 / height, color};
    if (Picasso::Detail::FindPathRectangle(path)) {
        Picasso::Detail::RasterizePath(
            path, {0, 0, width, height}, rule, Picasso::Antialias::GRAY, tolerance, &runs, EmitRun);
        return false;
    }
    auto contours = Picasso::Detail::FlattenPath(path, tolerance);
    if ((contours.size() == 1 && TryConvex(contours.front().points_, runs)) ||
        TryBoundary(contours, rule, tolerance, runs)) {
        return true;
    }
    Picasso::Detail::RasterizePath(
        path, {0, 0, width, height}, rule, Picasso::Antialias::GRAY, tolerance, &runs, EmitRun);
    return false;
}

}
