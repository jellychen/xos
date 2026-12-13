/**
 * @file path-operation.cc
 * @brief Boolean solver selection, rectangle arrangements and boundary reconstruction.
 */

#include "path-operation.h"
#include "../core/failure.h"

#include "curve-clip.h"
#include "curve-operation.h"
#include "path-geometry.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <utility>
#include <vector>

namespace XOS::Picasso {

namespace {

/**
 * @brief Boundary vertex ordered first by y, then by x.
 */
using Vertex = std::pair<double, double>;

/**
 * @brief Directed edges and signed endpoints of intervals with no node allocations.
 */
using DirectedEdge    = std::pair<Vertex, Vertex>;
using HorizontalEvent = std::pair<Vertex, int>;

/**
 * @brief Canonicalizes tiny interpolation differences where band edges meet.
 * @param x Horizontal coordinate in path units.
 * @param y Vertical coordinate in path units.
 * @return Vertex on a 2^-25 path-unit grid.
 */
Vertex MakeVertex(double x, double y) noexcept {
    constexpr double kScale = 33554432.0;
    return {std::round(y * kScale) / kScale, std::round(x * kScale) / kScale};
}

/**
 * @brief Converts an ordered graph vertex back to a Cartesian point.
 * @param vertex Vertex stored as y followed by x.
 * @return Point in path units.
 */
Point ToPoint(Vertex vertex) noexcept {
    return {vertex.second, vertex.first};
}

/**
 * @brief Adds a nonempty directed edge to the boundary graph.
 * @param edges Destination graph.
 * @param from Edge origin.
 * @param to Edge endpoint.
 */
void AddBoundary(std::vector<DirectedEdge>& edges, Vertex from, Vertex to) {
    if (from != to) {
        edges.emplace_back(from, to);
    }
}

/**
 * @brief Cancels horizontal intervals and appends the surviving oriented edges.
 * @param events Unsorted signed endpoints from each trapezoid.
 * @param edges Destination edge list.
 */
void AddHorizontals(std::vector<HorizontalEvent>& events, std::vector<DirectedEdge>& edges) {
    std::sort(events.begin(), events.end());
    std::int64_t winding = 0;
    Vertex       start{};
    auto         event = events.begin();
    while (event != events.end()) {
        /*
         * Collapse coincident endpoints before emitting anything between them.
         * At every change of y the running winding is already zero.
         */
        const Vertex point  = event->first;
        std::int64_t change = 0;
        do {
            change += event->second;
            ++event;
        } while (event != events.end() && event->first == point);
        if (change == 0) {
            continue;
        }
        for (std::int64_t layer = 0; layer < winding; ++layer) {
            AddBoundary(edges, start, point);
        }
        for (std::int64_t layer = 0; layer > winding; --layer) {
            AddBoundary(edges, point, start);
        }
        winding += change;
        start = point;
    }
}

/**
 * @brief Extracts exterior and hole edges into contiguous storage.
 * @param spans Filled trapezoids with disjoint interiors.
 * @return Directed edges, including remaining horizontal intervals.
 */
std::vector<DirectedEdge> BuildBoundary(std::span<const Detail::Trapezoid> spans) {
    std::vector<DirectedEdge>    edges;
    std::vector<DirectedEdge>    flat;
    std::vector<HorizontalEvent> current;
    std::vector<HorizontalEvent> below;
    double                       bandTop    = std::numeric_limits<double>::quiet_NaN();
    double                       bandBottom = bandTop;

    /**
     * @brief Cancels one ordinate at a time while retaining reusable event capacity.
     */
    const auto flush = [&](std::vector<HorizontalEvent>& events) {
        AddHorizontals(events, flat);
        events.clear();
    };
    edges.reserve(spans.size() * 2);
    for (const auto& span : spans) {
        const auto topLeft     = MakeVertex(span.top_left_, span.top_);
        const auto topRight    = MakeVertex(span.top_right_, span.top_);
        const auto bottomLeft  = MakeVertex(span.bottom_left_, span.bottom_);
        const auto bottomRight = MakeVertex(span.bottom_right_, span.bottom_);
        if (topLeft.first == bottomLeft.first) {
            continue;
        }

        /*
         * Equal signed intervals cancel wherever adjacent bands meet.
         */
        if (topLeft.first != bandTop) {
            flush(current);
            current.swap(below);
            if (topLeft.first != bandBottom) {
                flush(current);
            }
            bandTop    = topLeft.first;
            bandBottom = bottomLeft.first;
        }
        current.emplace_back(topLeft, 1);
        current.emplace_back(topRight, -1);
        below.emplace_back(bottomLeft, -1);
        below.emplace_back(bottomRight, 1);
        AddBoundary(edges, topRight, bottomRight);
        AddBoundary(edges, bottomLeft, topLeft);
    }
    flush(current);
    flush(below);
    edges.insert(edges.end(), flat.begin(), flat.end());
    return edges;
}

/**
 * @brief Measures the signed turn in image coordinates.
 * @param previous Incoming edge origin.
 * @param current Junction point.
 * @param next Candidate outgoing endpoint.
 * @return Turn in radians, positive clockwise.
 */
double Turn(Vertex previous, Vertex current, Vertex next) noexcept {
    const double ax = current.second - previous.second;
    const double ay = current.first - previous.first;
    const double bx = next.second - current.second;
    const double by = next.first - current.first;
    return std::atan2(ax * by - ay * bx, ax * bx + ay * by);
}

/**
 * @brief Stores the live outgoing range for one vertex in the flat boundary graph.
 */
struct Junction {
    /**
     * @brief Canonical position of the junction in path units.
     */
    Vertex vertex_;

    /**
     * @brief First outgoing slot in the adjacency list.
     */
    std::size_t first_;

    /**
     * @brief Exclusive end of the remaining outgoing slots.
     */
    std::size_t end_;
};

/**
 * @brief Consumes a prelinked graph without node allocations during contour traversal.
 */
class Boundary {
public:

    /**
     * @brief Groups outgoing edges and resolves their target indices.
     * @param edges Temporary directed edges from the band decomposition.
     * @throws std::logic_error If a target vertex has no outgoing edge.
     */
    explicit Boundary(std::vector<DirectedEdge> edges) {
        /*
         * Keep the original order for outgoing edges that tie in the turn test.
         */
        std::stable_sort(edges.begin(), edges.end(), [](const auto& a, const auto& b) {
            return a.first < b.first;
        });
        junctions_.reserve(edges.size());
        targets_.reserve(edges.size());
        for (std::size_t first = 0; first < edges.size();) {
            auto end = first + 1;
            while (end < edges.size() && edges[end].first == edges[first].first) {
                ++end;
            }
            junctions_.push_back({edges[first].first, first, end});
            first = end;
        }
        for (const auto& edge : edges) {
            const auto target = std::lower_bound(
                junctions_.begin(),
                junctions_.end(),
                edge.second,
                [](const Junction& junction, Vertex vertex) { return junction.vertex_ < vertex; });
            if (target == junctions_.end() || target->vertex_ != edge.second) {
                Detail::Fail<std::logic_error>("Picasso path boundary is open");
            }
            targets_.push_back(static_cast<std::size_t>(target - junctions_.begin()));
        }
    }

    /**
     * @brief Follows and removes one closed contour.
     * @param points Scratch storage for the ordered vertices.
     * @return True if a contour was found.
     * @throws std::logic_error If a contour terminates before returning to its start.
     */
    bool TakeContour(std::vector<Point>& points) {
        /*
         * Finished vertices never become live again.
         */
        while (next_ < junctions_.size() && junctions_[next_].first_ == junctions_[next_].end_) {
            ++next_;
        }
        if (next_ == junctions_.size()) {
            return false;
        }
        points.clear();
        const auto origin   = next_;
        auto       previous = origin;
        auto       current  = origin;
        do {
            auto& junction = junctions_[current];
            if (junction.first_ == junction.end_) {
                Detail::Fail<std::logic_error>("Picasso path boundary is open");
            }
            points.push_back(ToPoint(junction.vertex_));
            auto selected = junction.first_;
            if (previous != current && junction.end_ - selected > 1) {
                /*
                 * Rightmost continuation keeps contours with a point contact separate.
                 */
                const auto incoming = junctions_[previous].vertex_;
                double     best =
                    Turn(incoming, junction.vertex_, junctions_[targets_[selected]].vertex_);
                for (auto candidate = selected + 1; candidate < junction.end_; ++candidate) {
                    const auto next = junctions_[targets_[candidate]].vertex_;
                    const auto turn = Turn(incoming, junction.vertex_, next);
                    if (turn > best) {
                        best     = turn;
                        selected = candidate;
                    }
                }
            }
            previous           = current;
            current            = targets_[selected];
            targets_[selected] = targets_[--junction.end_];
        } while (current != origin);
        return true;
    }

private:

    /**
     * @brief Graph vertices sorted by position for target lookup.
     */
    std::vector<Junction> junctions_;

    /**
     * @brief Outgoing adjacency list storing indices into the junction vector.
     */
    std::vector<std::size_t> targets_;

    /**
     * @brief Index of the earliest vertex that can still begin a contour.
     */
    std::size_t next_ = 0;
};

/**
 * @brief Tests for a straight forward continuation without evaluating an angle.
 * @param previous Incoming edge origin.
 * @param current Junction position.
 * @param next Outgoing edge end.
 * @return Whether the junction can be omitted from the contour.
 */
bool IsStraight(Point previous, Point current, Point next) noexcept {
    const double ax = current.x_ - previous.x_;
    const double ay = current.y_ - previous.y_;
    const double bx = next.x_ - current.x_;
    const double by = next.y_ - current.y_;
    return ax * by - ay * bx == 0.0 && ax * bx + ay * by > 0.0;
}

/**
 * @brief Appends a closed winding contour after dropping collinear band joins.
 * @param output Destination of simplified commands.
 * @param points Snapped boundary vertices in traversal order.
 */
void AppendContour(Path& output, std::vector<Point>& points) {
    if (points.size() < 3) {
        return;
    }

    /*
     * Drop exactly collinear joins introduced by the horizontal band cuts.
     */
    const auto  first    = points.front();
    auto        previous = points.back();
    std::size_t count    = 0;
    for (std::size_t i = 0; i < points.size(); ++i) {
        const auto current = points[i];
        const auto next    = i + 1 == points.size() ? first : points[i + 1];
        if (!IsStraight(previous, current, next)) {
            points[count++] = current;
        }
        previous = current;
    }
    output.AddPolygon(std::span(points).first(count));
}

/**
 * @brief Traces both exterior edges of a vertically monotone stack in band order.
 * @param spans Nonempty trapezoids sorted from top to bottom.
 * @param output Empty destination written only after validating every join.
 * @return Whether this stack forms a single contour without junctions or holes.
 */
bool TraceMonotone(std::span<const Detail::Trapezoid> spans, Path& output) {
    /*
     * Most compound paths can be rejected before allocating a contour.
     */
    for (std::size_t i = 1; i < spans.size(); ++i) {
        if (spans[i - 1].bottom_ != spans[i].top_) {
            return false;
        }
    }
    std::vector<Point> points(2 * (spans.size() + 1));
    auto               left  = MakeVertex(spans.front().top_left_, spans.front().top_);
    auto               right = MakeVertex(spans.front().top_right_, spans.front().top_);
    points.front()           = ToPoint(left);
    for (std::size_t i = 0; i < spans.size(); ++i) {
        const auto& band = spans[i];
        if (i && (left == right || left != MakeVertex(band.top_left_, band.top_) ||
                  right != MakeVertex(band.top_right_, band.top_))) {
            return false;
        }
        points[i + 1] = ToPoint(right);
        if (i) {
            points[points.size() - i] = ToPoint(left);
        }
        const auto nextLeft  = MakeVertex(band.bottom_left_, band.bottom_);
        const auto nextRight = MakeVertex(band.bottom_right_, band.bottom_);
        if (nextLeft.first <= left.first || left.second > right.second ||
            nextLeft.second > nextRight.second || (left == right && nextLeft == nextRight)) {
            return false;
        }
        left  = nextLeft;
        right = nextRight;
    }
    points[spans.size() + 1] = ToPoint(right);
    points[spans.size() + 2] = ToPoint(left);
    points.erase(
        std::unique(
            points.begin(),
            points.end(),
            [](Point a, Point b) { return a.x_ == b.x_ && a.y_ == b.y_; }),
        points.end());
    AppendContour(output, points);
    return true;
}

/**
 * @brief Match binary32 coordinate precision at rectangle intersections.
 * @param x Horizontal component.
 * @param y Vertical component.
 * @return Vertex ordered by row then column.
 */
std::pair<double, double> RoundVertex(double x, double y) noexcept {
    return {float(y), float(x)};
}

/**
 * @brief Evaluates rectangle interiors on at most nine elementary cells.
 * @param first First axis-aligned rectangle.
 * @param second Second axis-aligned rectangle.
 * @param operation Set operation on the interiors.
 * @return Even-odd contours following the exposed cell boundaries.
 */
Path CombineRectangles(
    const Detail::Trapezoid& first,
    const Detail::Trapezoid& second,
    PathOperation            operation) {
    const auto            a0 = RoundVertex(first.top_left_, first.top_);
    const auto            a1 = RoundVertex(first.top_right_, first.bottom_);
    const auto            b0 = RoundVertex(second.top_left_, second.top_);
    const auto            b1 = RoundVertex(second.top_right_, second.bottom_);
    std::array<double, 4> x{a0.second, a1.second, b0.second, b1.second};
    std::array<double, 4> y{a0.first, a1.first, b0.first, b1.first};
    std::sort(x.begin(), x.end());
    std::sort(y.begin(), y.end());
    const auto columns = static_cast<int>(std::unique(x.begin(), x.end()) - x.begin()) - 1;
    const auto rows    = static_cast<int>(std::unique(y.begin(), y.end()) - y.begin()) - 1;

    /*
     * A zero cell border permits the same exposed-edge test at the bounds.
     */
    std::array<std::array<bool, 5>, 5> filled{};
    for (int j = 0; j < rows; ++j) {
        for (int i = 0; i < columns; ++i) {
            const bool inA = x[i] >= a0.second && x[i + 1] <= a1.second && y[j] >= a0.first &&
                             y[j + 1] <= a1.first;
            const bool inB = x[i] >= b0.second && x[i + 1] <= b1.second && y[j] >= b0.first &&
                             y[j + 1] <= b1.first;
            filled[j + 1][i + 1] = Detail::IncludesPathRegion(inA, inB, operation);
        }
    }

    /*
     * Include only exposed cell edges, with the interior on their right.
     */
    std::array<unsigned, 16> outgoing{};
    for (int j = 0; j < rows; ++j) {
        for (int i = 0; i < columns; ++i) {
            if (!filled[j + 1][i + 1]) {
                continue;
            }
            const int corner = j * 4 + i;
            outgoing[corner] |= !filled[j][i + 1] ? 1u : 0u;
            outgoing[corner + 1] |= !filled[j + 1][i + 2] ? 2u : 0u;
            outgoing[corner + 5] |= !filled[j + 2][i + 1] ? 4u : 0u;
            outgoing[corner + 4] |= !filled[j + 1][i] ? 8u : 0u;
        }
    }

    /*
     * At a shared corner, trace each of the two rectangles separately.
     * When there is area overlap, trace the outer cycle and then the hole.
     */
    const bool touches = std::max(a0.first, b0.first) == std::min(a1.first, b1.first) &&
                         std::max(a0.second, b0.second) == std::min(a1.second, b1.second);
    const int            turnFirst = touches ? 3 : 1;
    constexpr std::array kAdvance{1, 4, -1, -4};
    for (int v = 0; v < 16; ++v) {
        const auto mask = outgoing[v];
        for (int d = 0; d < 4; ++d) {
            if (mask & (1u << d)) {
                outgoing[v + kAdvance[d]] |= 1u << (d ^ 2);
            }
        }
    }
    Path       result;
    const auto point = [&](int i) { return Point{x[i % 4], y[i / 4]}; };
    for (int corner = 0; corner < 16; ++corner) {
        while (outgoing[corner]) {
            /*
             * Start on the first horizontal edge. Skip collinear cuts from
             * a rectangle whose top row does not coincide with this one.
             */
            int start = corner;
            if (outgoing[start] & 1u) {
                ++start;
                while (outgoing[start] == 5u && y[corner / 4] != std::max(a0.first, b0.first)) {
                    ++start;
                }
            }
            int v         = start;
            int direction = start == corner ? 1 : 2;
            result.MoveTo(point(start));
            do {
                const int previous = direction;
                if (v != start || !(outgoing[v] & (1u << direction))) {
                    for (const int turn : {turnFirst, 0, 4 - turnFirst, 2}) {
                        direction = (previous + turn) & 3;
                        if (outgoing[v] & (1u << direction)) {
                            break;
                        }
                    }
                }
                if (direction != previous && v != start) {
                    result.LineTo(point(v));
                }
                outgoing[v] &= ~(1u << direction);
                v += kAdvance[direction];
                outgoing[v] &= ~(1u << (direction ^ 2));
            } while (v != start);
            result.LineTo(point(start));
            result.Close();
        }
    }
    return result;
}

/**
 * @brief Intersect two sorted rectangles, keeping binary32 clipping endpoints.
 * @param a First box.
 * @param b Second box.
 * @return Clockwise rectangular contour or an empty path.
 */
Path IntersectBoxes(const Detail::Trapezoid& a, const Detail::Trapezoid& b) {
    const double left   = float(std::max(a.top_left_, b.top_left_));
    const double top    = float(std::max(a.top_, b.top_));
    const double right  = float(std::min(a.top_right_, b.top_right_));
    const double bottom = float(std::min(a.bottom_, b.bottom_));
    Path         out;
    if (left < right && top < bottom) {
        out.AddRectangle({left, top}, right - left, bottom - top);
    }
    return out;
}

/**
 * @brief Run the most specific applicable set operation.
 * @param first Left operand.
 * @param second Right operand.
 * @param operation Requested set predicate.
 * @param left Resolved left fill.
 * @param right Resolved right fill.
 * @return Oriented boundary or an empty optional if topology is unresolved.
 */
std::optional<Path> Evaluate(
    const Path&   first,
    const Path&   second,
    PathOperation operation,
    FillRule      left,
    FillRule      right) {
    /*
     * Empty annihilators never need intersection storage or a traversal of
     * the other operand, even if its curve count exceeds the graph budget.
     */
    if ((operation == PathOperation::INTERSECTION &&
         (first.Commands().empty() || second.Commands().empty())) ||
        (operation == PathOperation::DIFFERENCE && first.Commands().empty())) {
        return Path{};
    }
    auto a = Detail::FindPathRectangle(first), b = Detail::FindPathRectangle(second);
    if (a && b) {
        if (operation == PathOperation::INTERSECTION) {
            return IntersectBoxes(*a, *b);
        }
        return CombineRectangles(*a, *b, operation);
    }
    if (operation == PathOperation::INTERSECTION) {
        if (Detail::PathControlHull(first).Intersect(Detail::PathControlHull(second)).IsEmpty()) {
            return Path{};
        }
        if (a || b) {
            auto result = Detail::ClipConvexCurve(a ? second : first, a ? *a : *b);
            if (result) {
                return result;
            }
        }
    }
    auto result = Detail::CombineCurves(first, second, operation, left, right);
    if (result) {
        return result;
    }
    /*
     * Straight segments already form a polygon, so the band sweep introduces
     * no approximation of a curve when a large line arrangement exceeds budget.
     */
    const auto curved = [](const PathCommand& c) { return c.IsCurve(); };
    if (std::ranges::any_of(first.Commands(), curved) ||
        std::ranges::any_of(second.Commands(), curved)) {
        return std::nullopt;
    }
    return Detail::BoundaryPath(Detail::Tessellate(first, &second, operation, left, right, 0.1));
}
}

/**
 * @brief Evaluate a pair of paths using the fill of each operand unless overridden.
 * @param first Left path.
 * @param second Right path.
 * @param operation Set predicate.
 * @param firstRule Left fill override.
 * @param secondRule Right fill override.
 * @return Contours in even-odd form, or no value if the graph could not be assembled.
 */
std::optional<Path> TryCombineSimplePaths(
    const Path&   first,
    const Path&   second,
    PathOperation operation,
    FillRule      firstRule,
    FillRule      secondRule) {
    if (operation == PathOperation::REVERSE_DIFFERENCE) {
        return TryCombineSimplePaths(
            second, first, PathOperation::DIFFERENCE, secondRule, firstRule);
    }
    auto result = Evaluate(
        first,
        second,
        operation,
        first.ResolveFillRule(firstRule),
        second.ResolveFillRule(secondRule));
    if (result) {
        result->SetFillRule(FillRule::EVEN_ODD);
    }
    return result;
}

/**
 * @brief Combines filled interiors and returns their exterior and hole outlines.
 * @param first First operand.
 * @param second Second operand.
 * @param operation Set operation.
 * @param firstRule Fill rule of the first operand.
 * @param secondRule Fill rule of the second operand.
 * @param tolerance Legacy curve tolerance checked for compatibility.
 * @return Contours with their output fill rule.
 */
Path CombinePaths(
    const Path&   first,
    const Path&   second,
    PathOperation operation,
    FillRule      firstRule,
    FillRule      secondRule,
    double        tolerance) {
    if (!(std::isfinite(tolerance) && tolerance >= 1.0 / 65536.0)) {
        Detail::Fail<std::invalid_argument>("Picasso path tolerance out of range");
    }

    auto result = TryCombinePaths(first, second, operation, firstRule, secondRule);
    if (!result) {
        Detail::Fail<std::runtime_error>("Picasso path operation failed");
    }
    return std::move(*result);
}

/**
 * @brief Resolve a transient drawing outline, including degenerate stroke intersections.
 * @param first Filled drawing geometry.
 * @param second Stroke outline or clipping path in the same coordinate system.
 * @param operation Union for strokes or intersection for clips.
 * @param firstRule Fill convention of the drawing geometry.
 * @param secondRule Fill convention of the stroke or clip.
 * @param tolerance Maximum curve error for the winding sweep.
 * @return A filled outline for rasterization, with its own resolved fill rule.
 */
Path Detail::ResolveDrawPath(
    const Path&   first,
    const Path&   second,
    PathOperation operation,
    FillRule      firstRule,
    FillRule      secondRule,
    double        tolerance) {
    if (!(std::isfinite(tolerance) && tolerance >= 1.0 / 65536.0)) {
        Fail<std::invalid_argument>("Picasso path tolerance out of range");
    }
    if (auto result = TryCombinePaths(first, second, operation, firstRule, secondRule)) {
        return std::move(*result);
    }

    /*
     * Coincident dash caps can leave the curve graph without a closed walk.
     * Evaluate both winding counts in the same sweep so overlapping portions
     * receive paint exactly once. Keep this approximation local to drawing.
     */
    return BoundaryPath(Tessellate(
        first,
        &second,
        operation,
        first.ResolveFillRule(firstRule),
        second.ResolveFillRule(secondRule),
        std::min(tolerance, 0.05),
        nullptr,
        true));
}

/**
 * @brief Dissolves shared edges and traces each exterior or hole contour exactly once.
 * @param spans Disjoint interior intervals sorted into ascending horizontal bands.
 * @return Closed winding contours without internal band edges.
 */
Path Detail::BoundaryPath(std::span<const Trapezoid> spans) {
    Path output;
    if (spans.empty() || TraceMonotone(spans, output)) {
        return output;
    }
    Boundary           boundary(BuildBoundary(spans));
    std::vector<Point> points;
    while (boundary.TakeContour(points)) {
        AppendContour(output, points);
    }
    return output;
}

}
