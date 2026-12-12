/**
 * @file stroke.cc
 * @brief Portable polyline stroking with offset edges and dash subdivision.
 */

#include "stroke.h"
#include "../core/failure.h"

#include "flatten.h"
#include "path-geometry.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <numbers>
#include <stdexcept>

namespace XOS::Picasso {

namespace {

/**
 * @brief Stroke coordinates are measured in the same space as the centerline.
 */
constexpr double kTwoPi = 2.0 * std::numbers::pi;

/**
 * @brief Stores the traversal state of a repeating dash cycle.
 */
struct DashState {
    /**
     * @brief Index of the current interval in the dash cycle.
     */
    std::size_t index_;

    /**
     * @brief Remaining length of the current dash interval in user units.
     */
    double remaining_;

    /**
     * @brief Whether the current dash interval contributes visible geometry.
     */
    bool on_;
};

/**
 * @brief Returns the directed segment as a vector.
 * @param from Segment start.
 * @param to Segment end.
 * @return Displacement from start to end.
 */
Point Difference(Point from, Point to) noexcept {
    return {to.x_ - from.x_, to.y_ - from.y_};
}

/**
 * @brief Projects a displacement from a point.
 * @param point Start point.
 * @param vector Displacement before scaling.
 * @param scale Multiplier of the displacement.
 * @return Displaced point.
 */
Point Offset(Point point, Point vector, double scale = 1.0) noexcept {
    return {point.x_ + vector.x_ * scale, point.y_ + vector.y_ * scale};
}

/**
 * @brief Tests equality of adjacent contour vertices.
 * @param a First vertex.
 * @param b Second vertex.
 * @return Whether both coordinates are equal.
 */
bool IsSame(Point a, Point b) noexcept {
    return a.x_ == b.x_ && a.y_ == b.y_;
}

/**
 * @brief Returns the right normal of a direction.
 * @param direction Unit tangent in image coordinates.
 * @return Perpendicular unit vector.
 */
Point Normal(Point direction) noexcept {
    return {-direction.y_, direction.x_};
}

/**
 * @brief Normalizes a nonzero segment.
 * @param vector Nonzero displacement.
 * @return Unit tangent.
 */
Point Normalize(Point vector) noexcept {
    const double length = std::hypot(vector.x_, vector.y_);
    return {vector.x_ / length, vector.y_ / length};
}

/**
 * @brief Computes the oriented area of a pair of directions.
 * @param a First vector.
 * @param b Second vector.
 * @return Signed two-dimensional cross product.
 */
double Cross(Point a, Point b) noexcept {
    return a.x_ * b.y_ - a.y_ * b.x_;
}

/**
 * @brief Appends a polygon with positive image-space winding.
 * @param path Destination stroke geometry.
 * @param points Polygon boundary in arbitrary orientation.
 */
void AddPolygon(Path& path, std::span<const Point> points) {
    /*
     * Translate the area calculation to the first vertex for numerical stability.
     * Equal orientation lets overlapping stroke pieces compose as a single fill.
     */
    double      area  = 0.0;
    const Point start = points.front();
    for (std::size_t index = 2; index < points.size(); ++index) {
        area += Cross(Difference(start, points[index - 1]), Difference(start, points[index]));
    }
    if (area == 0.0) {
        return;
    }
    path.MoveTo(start);
    for (std::size_t index = 1; index < points.size(); ++index) {
        path.LineTo(points[area > 0.0 ? index : points.size() - index]);
    }
    path.Close();
}

/**
 * @brief Appends a circular sector bounded by a polyline.
 * @param path Destination stroke geometry.
 * @param center Sector center.
 * @param radius Radius in path units.
 * @param start First angle in radians.
 * @param sweep Signed angular extent in radians.
 * @param tolerance Maximum chord error in path units.
 */
void AddSector(
    Path&  path,
    Point  center,
    double radius,
    double start,
    double sweep,
    double tolerance) {
    /*
     * The maximum sagitta of a chord is radius * (1 - cos(angle / 2)).
     * Use at least four segments for a disk and avoid interpolating a duplicate endpoint.
     */
    const double step  = 2.0 * std::acos(std::clamp(1.0 - tolerance / radius, 0.0, 1.0));
    const double count = std::max(2.0, std::ceil(std::abs(sweep) / step));
    if (count > 65536.0) {
        Detail::Fail<std::length_error>("Picasso stroke arc exceeds subdivision limit");
    }
    const bool         isDisk   = std::abs(sweep) == kTwoPi;
    const int          segments = std::max(isDisk ? 4 : 2, static_cast<int>(count));
    std::vector<Point> polygon;
    polygon.reserve(static_cast<std::size_t>(segments) + 2);
    if (!isDisk) {
        polygon.push_back(center);
    }
    for (int i = 0; i < segments + !isDisk; ++i) {
        const double angle = start + sweep * (static_cast<double>(i) / segments);
        polygon.push_back(Offset(center, {std::cos(angle), std::sin(angle)}, radius));
    }
    AddPolygon(path, polygon);
}

/**
 * @brief Builds the offset strip between two centerline vertices.
 * @param path Destination stroke geometry.
 * @param from Segment start.
 * @param to Segment end.
 * @param tangent Unit segment direction.
 * @param radius Half the stroke width.
 */
void AddStrip(Path& path, Point from, Point to, Point tangent, double radius) {
    const Point      normal = Normal(tangent);
    const std::array corners{
        Offset(from, normal, -radius),
        Offset(to, normal, -radius),
        Offset(to, normal, radius),
        Offset(from, normal, radius)};
    AddPolygon(path, corners);
}

/**
 * @brief Adds the outside portion of a corner between two strips.
 * @param path Destination stroke geometry.
 * @param vertex Connected centerline point.
 * @param incoming Unit direction arriving at the vertex.
 * @param outgoing Unit direction departing the vertex.
 * @param style Join configuration.
 * @param tolerance Maximum cap or join chord error.
 */
void AddJoin(
    Path&              path,
    Point              vertex,
    Point              incoming,
    Point              outgoing,
    const StrokeStyle& style,
    double             tolerance) {
    const double cross  = Cross(incoming, outgoing);
    const double dot    = incoming.x_ * outgoing.x_ + incoming.y_ * outgoing.y_;
    const double radius = style.width_ * 0.5;
    if (cross == 0.0) {
        if (dot < 0.0 && style.join_ == LineJoin::ROUND) {
            AddSector(path, vertex, radius, 0.0, kTwoPi, tolerance);
        }
        return;
    }

    /*
     * The outside of a clockwise turn is left of its directed segments.
     */
    const double side = cross > 0.0 ? -radius : radius;
    const Point  a    = Offset(vertex, Normal(incoming), side);
    const Point  b    = Offset(vertex, Normal(outgoing), side);
    if (style.join_ == LineJoin::ROUND) {
        const Point radial = Difference(vertex, a);
        AddSector(
            path,
            vertex,
            radius,
            std::atan2(radial.y_, radial.x_),
            std::atan2(cross, dot),
            tolerance);
        return;
    }

    if (style.join_ == LineJoin::MITER) {
        /*
         * Intersect the offset lines only if the miter fits the requested limit.
         * The half-angle test rejects near reversals before division by cross.
         */
        const double cosineSquared = std::max(0.0, (1.0 + dot) * 0.5);
        if (cosineSquared > 0.0 && std::sqrt(cosineSquared) >= 1.0 / style.miter_limit_) {
            const Point      miter = Offset(a, incoming, Cross(Difference(a, b), outgoing) / cross);
            const std::array corners{vertex, a, miter, b};
            AddPolygon(path, corners);
            return;
        }
    }
    const std::array corners{vertex, a, b};
    AddPolygon(path, corners);
}

/**
 * @brief Emits the two continuous offset boundaries of a mitered polyline.
 * @param path Destination for the completed outline.
 * @param points Distinct consecutive centerline vertices.
 * @param closed Whether the final edge joins the first vertex.
 * @param style Validated miter join and endpoint configuration.
 * @param sides Reusable boundary vertices shared by successive visible dash runs.
 * @return False before writing if a bevel or overlapping corner trims need individual strips.
 */
bool TryMiterOutline(
    Path&                              path,
    std::span<const Point>             points,
    bool                               closed,
    const StrokeStyle&                 style,
    std::vector<std::array<Point, 2>>& sides) {
    if (style.join_ != LineJoin::MITER || (!closed && style.cap_ == LineCap::ROUND) ||
        points.size() < 3) {
        return false;
    }

    /*
     * Each end may consume up to half its segment. This keeps both offset edges
     * advancing, so internal cross sections cancel in winding even at self-intersections.
     */
    const double radius = style.width_ * 0.5;
    const double limit  = 1048576.0 - radius;
    sides.clear();
    sides.reserve(points.size());
    Point delta =
        closed ? Difference(points.back(), points.front()) : Difference(points[0], points[1]);
    double length = std::hypot(delta.x_, delta.y_);
    Point  tangent{delta.x_ / length, delta.y_ / length};
    for (std::size_t i = 0; i < points.size(); ++i) {
        const Point vertex = points[i];
        if (std::abs(vertex.x_) > limit || std::abs(vertex.y_) > limit) {
            return false;
        }
        const bool firstCap = !closed && i == 0;
        const bool lastCap  = !closed && i + 1 == points.size();
        Point      center   = vertex;
        Point      offset   = Normal(tangent);
        if (firstCap || lastCap) {
            if (style.cap_ == LineCap::SQUARE) {
                center = Offset(center, tangent, firstCap ? -radius : radius);
            }
        } else {
            const Point  outgoing = Difference(vertex, points[i + 1 == points.size() ? 0 : i + 1]);
            const double nextLength = std::hypot(outgoing.x_, outgoing.y_);
            const Point  next{outgoing.x_ / nextLength, outgoing.y_ / nextLength};
            const double denom = 1.0 + tangent.x_ * next.x_ + tangent.y_ * next.y_;
            if (!(denom > 0.0 && denom * 0.5 >= 1.0 / (style.miter_limit_ * style.miter_limit_))) {
                return false;
            }
            const double trim = radius * std::abs(Cross(tangent, next)) / denom;
            if (trim * 2.0 >= std::min(length, nextLength)) {
                return false;
            }
            offset  = {-(tangent.y_ + next.y_) / denom, (tangent.x_ + next.x_) / denom};
            tangent = next;
            length  = nextLength;
        }
        sides.push_back({Offset(center, offset, -radius), Offset(center, offset, radius)});
    }

    path.MoveTo(sides.front()[0]);
    for (std::size_t i = 1; i < sides.size(); ++i) {
        path.LineTo(sides[i][0]);
    }
    if (closed) {
        path.Close();
        path.MoveTo(sides.back()[1]);
    } else {
        path.LineTo(sides.back()[1]);
    }
    for (std::size_t i = sides.size() - 1; i > 0; --i) {
        path.LineTo(sides[i - 1][1]);
    }
    path.Close();
    return true;
}

/**
 * @brief Emits the winding-fill pieces for one uninterrupted visible contour.
 * @param path Destination stroke geometry.
 * @param points Writable vertices of a run; consecutive duplicates are compacted in place.
 * @param closed Whether the last point connects to the first.
 * @param style Stroke settings.
 * @param tolerance Maximum curve chord error for round geometry.
 * @param sides Optional analytic miter scratch, or null to retain individual strips.
 */
void StrokeContour(
    Path&                              path,
    std::span<Point>                   points,
    bool                               closed,
    const StrokeStyle&                 style,
    double                             tolerance,
    std::vector<std::array<Point, 2>>* sides) {
    if (points.size() < 2) {
        return;
    }

    /*
     * Duplicate vertices have no tangent. A fully degenerate path still has
     * round endpoint coverage when round caps were requested.
     */
    points = points.first(std::unique(points.begin(), points.end(), IsSame) - points.begin());
    if (closed && points.size() > 1 && IsSame(points.front(), points.back())) {
        points = points.first(points.size() - 1);
    }
    const double radius = style.width_ * 0.5;
    if (points.size() == 1) {
        if (style.cap_ == LineCap::ROUND) {
            AddSector(path, points.front(), radius, 0.0, kTwoPi, tolerance);
        }
        return;
    }

    /*
     * Open paths receive endpoints. Closed paths instead join the last and first strips.
     */
    if (sides && TryMiterOutline(path, points, closed, style, *sides)) {
        return;
    }
    if (!closed && points.size() == 2 && style.cap_ == LineCap::BUTT) {
        AddStrip(
            path,
            points.front(),
            points.back(),
            Normalize(Difference(points.front(), points.back())),
            radius);
        return;
    }
    const std::size_t edgeCount = closed ? points.size() : points.size() - 1;
    const Point       first     = Normalize(Difference(points.front(), points[1]));
    Point             previous  = first;
    for (std::size_t index = 0; index < edgeCount; ++index) {
        const Point from    = points[index];
        const Point to      = points[(index + 1) % points.size()];
        const Point tangent = Normalize(Difference(from, to));
        AddStrip(path, from, to, tangent, radius);
        if (index > 0) {
            AddJoin(path, from, previous, tangent, style, tolerance);
        }
        previous = tangent;
    }
    if (closed) {
        AddJoin(path, points.front(), previous, first, style, tolerance);
    } else if (style.cap_ == LineCap::SQUARE) {
        AddStrip(path, Offset(points.front(), first, -radius), points.front(), first, radius);
        AddStrip(path, points.back(), Offset(points.back(), previous, radius), previous, radius);
    } else if (style.cap_ == LineCap::ROUND) {
        AddSector(path, points.front(), radius, 0.0, kTwoPi, tolerance);
        AddSector(path, points.back(), radius, 0.0, kTwoPi, tolerance);
    }
}

/**
 * @brief Advances one dash, flipping visibility even for an odd-length cycle.
 * @param state Current traversal position.
 * @param dashes Validated, nonempty on/off lengths.
 */
void NextDash(DashState& state, std::span<const double> dashes) noexcept {
    state.index_     = (state.index_ + 1) % dashes.size();
    state.remaining_ = dashes[state.index_];
    state.on_        = !state.on_;
}

/**
 * @brief Applies the phase to the start of a new subpath.
 * @param style Stroke parameters.
 * @param period Full period, including a second traversal for odd cycles.
 * @return Dash state at arc length zero.
 */
DashState StartDash(const StrokeStyle& style, double period) noexcept {
    auto   dashes = style.dashes_;
    double phase  = std::fmod(style.dash_offset_, period);
    if (phase < 0.0) {
        phase += period;
    }
    DashState state{0, dashes.front(), true};
    /*
     * Leave an on-dash with zero length at the current point when phase is zero.
     */
    while (phase > 0.0 && phase >= state.remaining_) {
        phase -= state.remaining_;
        NextDash(state, dashes);
    }
    state.remaining_ -= phase;
    return state;
}

/**
 * @brief Checks whether the input centerline can use fixed-grid subdivision for dash lengths.
 * @param path Original path with validated control points.
 * @param intervals On and off distances in path units.
 * @param tolerance Maximum curve error in path units.
 * @return True for curved centerlines exactly representable on the subpixel lattice.
 */
bool CanUseDashGrid(
    const Path&             path,
    std::span<const double> intervals,
    double                  tolerance) noexcept {
    /*
     * Fine geometry queries keep the continuous evaluator. Never round original
     * controls or endpoints to make a path eligible for the grid.
     */
    if (tolerance < 1.0 / 16.0 ||
        std::ranges::any_of(
            intervals, [](double length) { return length > 0.0 && length < 1.0 / 256.0; })) {
        return false;
    }
    bool hasCurve = false;
    for (const auto& command : path.Commands()) {
        const bool cubic = command.verb_ == PathVerb::CUBIC;
        hasCurve |= cubic;
        const unsigned count = cubic ? 3 : command.verb_ == PathVerb::CLOSE ? 0 : 1;
        for (unsigned i = 0; i < count; ++i) {
            const double x = command.points_[i].x_ * 256.0;
            const double y = command.points_[i].y_ * 256.0;
            if (x != std::trunc(x) || y != std::trunc(y)) {
                return false;
            }
        }
    }
    return hasCurve;
}

/**
 * @brief Splits a polyline into visible dash runs, retaining connected joins.
 * @param path Destination outline.
 * @param contour Flattened input centerline.
 * @param style Dash settings.
 * @param period Positive total dash period.
 * @param fixedGrid Whether lengths use subpixel-grid centerline vertices.
 * @param tolerance Maximum curve approximation error.
 * @param sides Optional reusable miter workspace.
 */
void StrokeDashes(
    Path&                              path,
    const Detail::Contour&             contour,
    const StrokeStyle&                 style,
    double                             period,
    bool                               fixedGrid,
    double                             tolerance,
    std::vector<std::array<Point, 2>>* sides) {
    const auto&              points = contour.points_;
    std::vector<Point>       vertices;
    std::vector<std::size_t> ends;
    std::size_t              start     = 0;
    auto                     state     = StartDash(style, period);
    std::size_t              steps     = 0;
    const std::size_t        edgeCount = contour.closed_ ? points.size() : points.size() - 1;
    for (std::size_t index = 0; index < edgeCount; ++index) {
        const Point  from     = points[index];
        const Point  to       = points[(index + 1) % points.size()];
        const Point  delta    = Difference(from, to);
        const double length   = std::hypot(delta.x_, delta.y_);
        double       distance = 0.0;

        /*
         * Split in cumulative segment distance, keeping the exact original endpoint
         * when a run reaches a vertex. Zero-length on dashes remain cap candidates.
         */
        while (distance < length || state.remaining_ == 0.0) {
            if (++steps > 1000000) {
                Detail::Fail<std::length_error>("Picasso dash subdivision budget exceeded");
            }
            const double advance = std::min(length - distance, state.remaining_);
            const double end     = distance + advance;
            const Point  a       = length == 0.0 ? from : Offset(from, delta, distance / length);
            const Point  b       = end >= length ? to : Offset(from, delta, end / length);
            if (state.on_ && advance == 0.0 && style.cap_ == LineCap::SQUARE && length > 0.0 &&
                style.dashes_[state.index_] == 0.0) {
                /*
                 * The cap pair of a zero-length dash is an oriented square.
                 * Emit it before duplicate run vertices would discard its tangent.
                 */
                const Point  tangent{delta.x_ / length, delta.y_ / length};
                const double radius = style.width_ * 0.5;
                AddStrip(
                    path, Offset(a, tangent, -radius), Offset(a, tangent, radius), tangent, radius);
            } else if (state.on_) {
                if (vertices.size() == start) {
                    vertices.push_back(a);
                }
                vertices.push_back(b);
            }
            distance = end;
            state.remaining_ -= advance;
            if (state.remaining_ == 0.0 || (fixedGrid && state.remaining_ < 1.0 / 512.0)) {
                if (vertices.size() != start) {
                    start = vertices.size();
                    ends.push_back(start);
                }
                /*
                 * A transition within half a subpixel belongs to this vertex.
                 * Carry the distance into the next interval to preserve dash phase.
                 */
                const double residual = state.remaining_;
                NextDash(state, style.dashes_);
                state.remaining_ += residual;
                if (fixedGrid && state.on_ && state.remaining_ > 0.0 && distance == length &&
                    length > 0.0 && style.cap_ == LineCap::BUTT && index + 1 < edgeCount) {
                    /*
                     * A newly visible butt dash at a shared vertex starts with
                     * the incoming face. Preserve its outside corner when the
                     * next segment changes direction at that same point.
                     */
                    const Point next = points[(index + 2) % points.size()];
                    if (!IsSame(to, next)) {
                        AddJoin(
                            path,
                            to,
                            Normalize(delta),
                            Normalize(Difference(to, next)),
                            style,
                            tolerance);
                    }
                }
            }
        }
    }
    if (vertices.size() != start) {
        ends.push_back(vertices.size());
    }
    if (ends.empty()) {
        return;
    }

    /*
     * Store all dash vertices contiguously. A closed seam must still emit the joined
     * last and first run first, followed by the intervening runs in traversal order.
     */
    const bool seam = contour.closed_ && IsSame(vertices.front(), points.front()) &&
                      IsSame(vertices.back(), points.front());
    if (path.Commands().empty()) {
        /*
         * A two-point strip uses five verbs. Bound the initial reservation since
         * zero-length butt dashes can disappear during outline construction.
         */
        constexpr std::size_t kInitialLimit = 8192;
        path.ReserveCommands(std::min(kInitialLimit, vertices.size() + 3 * ends.size()));
    }
    std::size_t firstRun = 0, lastRun = ends.size();
    if (seam && ends.size() > 1) {
        const auto lastStart = ends[ends.size() - 2];
        vertices.reserve(vertices.size() + ends.front() - 1);
        for (std::size_t i = 1; i < ends.front(); ++i) {
            vertices.push_back(vertices[i]);
        }
        StrokeContour(path, std::span(vertices).subspan(lastStart), false, style, tolerance, sides);
        ++firstRun;
        --lastRun;
    }
    for (auto i = firstRun; i < lastRun; ++i) {
        const auto begin = i == 0 ? 0 : ends[i - 1];
        StrokeContour(
            path,
            std::span(vertices).subspan(begin, ends[i] - begin),
            seam && ends.size() == 1,
            style,
            tolerance,
            sides);
    }
}

/**
 * @brief Validates stroke parameters and derives the full dash period.
 * @param style Caller-supplied stroke settings.
 * @return Positive period for dashed paths, or zero for a continuous stroke.
 */
double ValidateStyle(const StrokeStyle& style) {
    if (!std::isfinite(style.width_) || style.width_ < 0.0 || !std::isfinite(style.miter_limit_) ||
        style.miter_limit_ <= 0.0 || !std::isfinite(style.dash_offset_)) {
        Detail::Fail<std::invalid_argument>("Picasso stroke dimensions out of range");
    }

    double period = 0.0;
    for (const double length : style.dashes_) {
        if (!std::isfinite(length) || length < 0.0) {
            Detail::Fail<std::invalid_argument>("Picasso dash length out of range");
        }
        period += length;
    }
    if ((style.dashes_.size() % 2) != 0) {
        period *= 2.0;
    }
    if ((!style.dashes_.empty() && period <= 0.0) || !std::isfinite(period)) {
        Detail::Fail<std::invalid_argument>("Picasso dash period out of range");
    }
    return period;
}

}

/**
 * @brief Expands flattened stroke centerlines into positive-winding coverage geometry.
 * @param path Input centerline.
 * @param style Stroke settings.
 * @param tolerance Maximum curve approximation error.
 * @param mergeMiters Whether to merge internal strip edges before analytic rasterization.
 * @return Stroke geometry suitable for a single winding-fill operation.
 */
Path Detail::BuildStrokeOutline(
    const Path&        path,
    const StrokeStyle& style,
    double             tolerance,
    bool               mergeMiters) {
    const double         period    = ValidateStyle(style);
    const bool           fixedGrid = period > 0.0 && CanUseDashGrid(path, style.dashes_, tolerance);
    std::vector<Contour> contours;
    FlattenPath(path, tolerance, contours, fixedGrid);
    Path output;
    if (style.width_ == 0.0) {
        return output;
    }
    std::vector<std::array<Point, 2>> workspace;
    auto*                             sides = mergeMiters ? &workspace : nullptr;
    for (auto& contour : contours) {
        if (period == 0.0) {
            StrokeContour(output, contour.points_, contour.closed_, style, tolerance, sides);
        } else {
            StrokeDashes(output, contour, style, period, fixedGrid, tolerance, sides);
        }
    }
    return output;
}

/**
 * @brief Generates the independently wound strips and joins of a stroke.
 * @param path Centerline in user coordinates.
 * @param style Stroke width, caps, joins and dash pattern.
 * @param tolerance Maximum deviation in user units.
 * @return Geometry retaining the original vertices for fixed-point conversion and queries.
 */
Path StrokeOutline(const Path& path, const StrokeStyle& style, double tolerance) {
    return Detail::BuildStrokeOutline(path, style, tolerance, false);
}

/**
 * @brief Removes the interior seams between expanded stroke components.
 * @param style Stroke geometry, including the optionally repeating dash cycle.
 * @param tolerance Curve flattening tolerance in user units.
 * @return Closed independent contours of the stroke envelope.
 */
Path Path::ToStrokePath(const StrokeStyle& style, double tolerance) const {
    const auto expanded = StrokeOutline(*this, style, tolerance);
    return Detail::BoundaryPath(Detail::Tessellate(
        expanded, nullptr, PathOperation::UNION, FillRule::WINDING, FillRule::WINDING, tolerance));
}

}
