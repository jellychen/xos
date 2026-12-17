/**
 * @file
 * @brief Produces vector walls by trimming inward edge offsets and reflex arcs.
 */

#include "offset-walls.h"

#include "trace-thin-ring.h"
#include "../../geometry/extrusion-segments.h"
#include "../../geometry/ring-index.h"

#include "../../geometry/scan-line.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <unordered_map>

namespace XOS::PrinterSlicer::Detail {

namespace {

/**
 * @brief Clearance slack for offset candidates that are tangent to their source.
 */
constexpr double kClipSlack = 1e-10;

/**
 * @brief Spatial tolerance used to join trimmed segment endpoints in millimeters.
 */
constexpr double kJoin = 1e-7;

/**
 * @brief Fixed maximum departure of polygonal arc tangents from analytic arcs.
 */
constexpr double kArcTolerance = 0.002;

/**
 * @brief Represents a trimmed directed segment along an inset boundary.
 */
using Fragment = std::array<glm::dvec2, 2>;

/**
 * @brief Removes portions of a candidate that lie too near the boundary or outside material.
 * @param index Indexed mesh section.
 * @param a Beginning of the candidate in local XY.
 * @param b End of the candidate in local XY.
 * @param radius Required inset in millimeters.
 * @param fragments Destination for the surviving pieces.
 */
void ClipCandidate(
    const EdgeIndex&       index,
    glm::dvec2             a,
    glm::dvec2             b,
    double                 radius,
    std::vector<Fragment>& fragments) {
    const double length = glm::length(b - a);
    if (length <= kJoin) {
        return;
    }

    // The inset boundary lies on the shifted edge or arc wherever no other edge is closer.
    const auto direction = (b - a) / length;
    const auto blocked   = ScanCapsules(index, a, direction, {0.0, length}, radius - kClipSlack);
    for (const auto range : Subtract(
             {
                 {0.0, length}
    },
             blocked)) {
        if (range.y - range.x > kJoin &&
            Contains(index, a + direction * (0.5 * (range.x + range.y)))) {
            fragments.push_back({a + direction * range.x, a + direction * range.y});
        }
    }
}

/**
 * @brief Approximates a circular offset at a reflex corner by a circumscribed polyline.
 * @param index Section boundary index.
 * @param vertex Corner in local coordinates.
 * @param previous Left normal of the incoming edge.
 * @param next Left normal of the outgoing edge.
 * @param radius Inset radius in millimeters.
 * @param fragments Destination receiving clipped pieces.
 */
void AddReflexArc(
    const EdgeIndex&       index,
    glm::dvec2             vertex,
    glm::dvec2             previous,
    glm::dvec2             next,
    double                 radius,
    std::vector<Fragment>& fragments) {
    const double angle = std::atan2(Cross(previous, next), glm::dot(previous, next));
    if (angle >= -1e-12) {
        return;
    }

    // Tangents preserve clearance throughout each segment, including its midpoint.
    const double stepLimit = 2.0 * std::acos(radius / (radius + kArcTolerance));
    const auto   count     = static_cast<std::size_t>(std::ceil(-angle / stepLimit));
    const double step      = angle / static_cast<double>(count);
    const double inflated  = radius / std::cos(step * 0.5);
    auto         last      = vertex + radius * previous;
    for (std::size_t i = 0; i < count; ++i) {
        const double at = (static_cast<double>(i) + 0.5) * step;
        const auto   point =
            vertex + inflated * (std::cos(at) * previous + std::sin(at) * Left(previous));
        ClipCandidate(index, last, point, radius, fragments);
        last = point;
    }
    ClipCandidate(index, last, vertex + radius * next, radius, fragments);
}

/**
 * @brief Maps spatial cell coordinates to a compact lookup key.
 * @param x Horizontal cell index.
 * @param y Vertical cell index.
 * @return Mixed key, subject to exact position checks after lookup.
 */
std::uint64_t CellKey(std::int64_t x, std::int64_t y) noexcept {
    return static_cast<std::uint64_t>(x) * 0x9e3779b97f4a7c15ull +
           static_cast<std::uint64_t>(y) * 0xbf58476d1ce4e5b9ull;
}

/**
 * @brief Stitches surviving inset fragments into wall paths, preserving open fragments as warnings.
 * @param index Section boundary index for checking short connections.
 * @param fragments Directed pieces inside the section.
 * @param radius Offset distance governing valid joins.
 * @param origin Translation back to input XY.
 * @param width Extrusion width in millimeters.
 * @param role Wall role to assign.
 * @param limit Maximum number of paths on this layer.
 * @param stop Cooperative cancellation.
 * @param layer Path destination and warning flag.
 * @return Failure or NONE.
 */
SliceError Stitch(
    const EdgeIndex&             index,
    const std::vector<Fragment>& fragments,
    double                       radius,
    glm::dvec2                   origin,
    double                       width,
    PathRole                     role,
    std::size_t                  limit,
    StopToken                    stop,
    Layer&                       layer) {
    // Index starts and ends separately so open paths can grow in both directions.
    std::array<std::unordered_multimap<std::uint64_t, std::size_t>, 2> positions;
    for (auto& side : positions) {
        side.reserve(fragments.size());
    }
    const auto cell = [](double v) { return static_cast<std::int64_t>(std::floor(v / kJoin)); };
    for (std::size_t i = 0; i < fragments.size(); ++i) {
        for (std::size_t side = 0; side < 2; ++side) {
            const auto point = fragments[i][side];
            positions[side].emplace(CellKey(cell(point.x), cell(point.y)), i);
        }
    }

    std::vector<bool> used(fragments.size());
    const auto        find = [&](glm::dvec2 point, std::size_t side) {
        std::size_t best     = fragments.size();
        double      distance = kJoin * kJoin;
        for (std::int64_t dx : {-1, 0, 1}) {
            for (std::int64_t dy : {-1, 0, 1}) {
                const auto key           = CellKey(cell(point.x) + dx, cell(point.y) + dy);
                const auto [first, last] = positions[side].equal_range(key);
                for (auto entry = first; entry != last; ++entry) {
                    const auto   i      = entry->second;
                    const auto   delta  = fragments[i][side] - point;
                    const double square = glm::dot(delta, delta);
                    if (!used[i] && (square < distance || (square == distance && i < best))) {
                        best     = i;
                        distance = square;
                    }
                }
            }
        }
        return best;
    };

    for (std::size_t i = 0; i < fragments.size(); ++i) {
        if (stop.stop_requested()) {
            return {ErrorCode::CANCELLED, "Cancelled while stitching walls."};
        }
        if (used[i]) {
            continue;
        }
        if (layer.paths_.size() == limit) {
            return {ErrorCode::RESOURCE_LIMIT, "Wall path limit exceeded."};
        }

        Toolpath path{
            {fragments[i][0], fragments[i][1]},
            role, width, false
        };
        used[i] = true;
        while (true) {
            const auto delta = path.points_.back() - path.points_.front();
            if (path.points_.size() >= 3 && glm::dot(delta, delta) <= kJoin * kJoin) {
                path.points_.pop_back();
                path.closed_ = path.points_.size() >= 3;
                break;
            }
            const auto next = find(path.points_.back(), 0);
            if (next == fragments.size()) {
                break;
            }
            used[next] = true;
            path.points_.push_back(fragments[next][1]);
        }
        if (!path.closed_) {
            std::vector<glm::dvec2> prefix;
            auto                    first = path.points_.front();
            while (true) {
                const auto previous = find(first, 1);
                if (previous == fragments.size()) {
                    break;
                }
                used[previous] = true;
                first          = fragments[previous][0];
                prefix.push_back(first);
            }
            path.points_.insert(path.points_.begin(), prefix.rbegin(), prefix.rend());
            // Two approximated arcs can fall short of a true join after analytic clipping.
            const auto   start = path.points_.back();
            const auto   delta = path.points_.front() - start;
            const double gap   = glm::length(delta);
            if (path.points_.size() >= 3 && gap > kJoin && gap <= kArcTolerance * 2.0 &&
                Contains(index, start + delta * 0.5) &&
                ScanCapsules(index, start, delta / gap, {0.0, gap}, radius - kJoin).empty()) {
                path.closed_ = true;
            } else {
                layer.has_unresolved_walls_ = true;
            }
        }
        for (auto& point : path.points_) {
            point += origin;
        }
        layer.paths_.push_back(std::move(path));
    }
    return {};
}

/**
 * @brief Detects whether nearby rings could modify this ring's offset.
 * @param index Layer boundary hierarchy.
 * @param clearance Conservative separation distance.
 * @return True if it is safe to offset the ring without clipping against other rings.
 */
bool IsSeparated(const EdgeIndex& index, double clearance) {
    for (const auto& edge : index.edges_) {
        const auto low  = glm::min(edge.a_, edge.b_) - glm::dvec2(clearance);
        const auto high = glm::max(edge.a_, edge.b_) + glm::dvec2(clearance);
        bool       near = false;
        VisitEdges(
            index,
            [&](const Bounds& box) {
                return !near && glm::all(glm::lessThanEqual(low, box[1])) &&
                       glm::all(glm::lessThanEqual(box[0], high));
            },
            [&](const Edge& other) {
                if (&edge < &other && other.ring_ != edge.ring_ &&
                    glm::all(glm::lessThanEqual(low, glm::max(other.a_, other.b_))) &&
                    glm::all(glm::lessThanEqual(glm::min(other.a_, other.b_), high))) {
                    near = true;
                }
            });
        if (near) {
            return false;
        }
    }
    return true;
}

/**
 * @brief Offsets a convex boundary directly, while rejecting vanishing or reversed edges.
 * @param contour Convex exterior or convex hole in input XY.
 * @param radius Offset distance in millimeters.
 * @param path Destination for the resulting path.
 * @return True if the generated wall can be used without general clipping.
 */
bool OffsetConvex(const Contour& contour, double radius, Toolpath& path) {
    const auto& points = contour.points_;
    path.points_.reserve(points.size());
    for (std::size_t i = 0; i < points.size(); ++i) {
        const auto   a        = points[i];
        const auto   b        = points[(i + 1) % points.size()];
        const auto   previous = points[(i + points.size() - 1) % points.size()];
        const auto   n0       = Left(glm::normalize(a - previous));
        const auto   n1       = Left(glm::normalize(b - a));
        const double turn     = Cross(n0, n1);
        const double dot      = glm::dot(n0, n1);
        if (contour.hole_) {
            if (turn >= 0.0) {
                return false;
            }
            const double angle     = std::atan2(turn, dot);
            const double stepLimit = 2.0 * std::acos(radius / (radius + kArcTolerance));
            const auto   count     = static_cast<std::size_t>(std::ceil(-angle / stepLimit));
            const double step      = angle / static_cast<double>(count);
            const double inflated  = radius / std::cos(step * 0.5);
            for (std::size_t j = 0; j < count; ++j) {
                const double at = (static_cast<double>(j) + 0.5) * step;
                path.points_.push_back(
                    a + inflated * (std::cos(at) * n0 + std::sin(at) * Left(n0)));
            }
        } else {
            if (turn <= 0.0 || dot <= -1.0 + 1e-12) {
                return false;
            }
            path.points_.push_back(a + radius * (n0 + n1) / (1.0 + dot));
        }
    }

    // Positive edge lengths in the original direction certify a nonempty convex erosion.
    if (!contour.hole_) {
        for (std::size_t i = 0; i < points.size(); ++i) {
            const auto next = (i + 1) % points.size();
            if (glm::dot(path.points_[next] - path.points_[i], points[next] - points[i]) <= kJoin) {
                return false;
            }
        }
    }
    return true;
}

/**
 * @brief Builds a complete wall pass directly when all islands have separated convex boundaries.
 * @param layer Layer containing the normalized contours.
 * @param radius Inset distance.
 * @param width Nominal extrusion width.
 * @param role Wall path role.
 * @param separated Ring separation certified for at least the requested offset.
 * @param paths Scratch output, committed only after all rings succeed.
 * @return True if the entire offset was produced by the direct solver.
 */
bool OffsetSeparated(
    const Layer&           layer,
    double                 radius,
    double                 width,
    PathRole               role,
    bool                   separated,
    std::vector<Toolpath>& paths) {
    paths.clear();
    if (!separated) {
        return false;
    }
    for (std::size_t i = 0; i < layer.contours_.size(); ++i) {
        auto& path = paths.emplace_back(Toolpath{{}, role, width, true});
        if (!OffsetConvex(layer.contours_[i], radius, path)) {
            return false;
        }
    }
    return true;
}

/**
 * @brief Fits a variable bead between the two long sides of a narrow tapered quadrilateral.
 * @param section All model boundaries for whole-segment clearance checks.
 * @param ring Exterior strip polygon in input coordinates.
 * @param origin XY translation for local calculations.
 * @param options Width and path budget.
 * @param layer Destination for the certified open path.
 * @return Failure or NONE, leaving unsupported shapes to the normal preflight.
 */
SliceError AddTaper(
    const EdgeIndex&    section,
    const Contour&      ring,
    glm::dvec2          origin,
    const SliceOptions& options,
    Layer&              layer) {
    const auto& p = ring.points_;
    if (ring.hole_ || p.size() != 4) {
        return {};
    }
    std::size_t side = 0;
    for (std::size_t i = 1; i < 4; ++i) {
        if (glm::length(p[(i + 1) % 4] - p[i]) > glm::length(p[(side + 1) % 4] - p[side])) {
            side = i;
        }
    }
    const auto   a = p[side] - origin, b = p[(side + 1) % 4] - origin;
    const auto   c = p[(side + 3) % 4] - origin, d = p[(side + 2) % 4] - origin;
    const double width = options.line_width_, height = layer.top_z_ - layer.bottom_z_;
    if (glm::length(c - a) >= width || glm::length(d - b) >= width ||
        glm::dot(b - a, d - c) <= 0.0) {
        return {};
    }
    const auto   start = (a + c) * 0.5, end = (b + d) * 0.5;
    const double length = glm::length(end - start);
    if (length <= 2.0 * width) {
        return {};
    }
    const auto   axis  = (end - start) / length;
    const double inset = width * 0.5;
    // Subdivide by width change rather than absolute length to bound work on long strips.
    const auto count = static_cast<std::size_t>(std::clamp(
        std::ceil(std::abs(glm::length(c - a) - glm::length(d - b)) / (0.05 * width)), 2.0, 32.0));
    Toolpath   path{{}, PathRole::THIN_WALL, 0.0, false};
    for (std::size_t i = 0; i <= count; ++i) {
        const auto point = start + axis * std::lerp(inset, length - inset, double(i) / count);
        if (i) {
            const auto   previous = path.points_.back() - origin;
            const double fitted   = FittedBeadWidth(section, previous, point, width);
            if (fitted < height || !Contains(section, (point + previous) * 0.5)) {
                return {};
            }
            path.width_ = std::max(path.width_, fitted);
            path.segment_widths_.push_back(fitted);
        }
        path.points_.push_back(point + origin);
    }
    if (layer.paths_.size() >= options.max_paths_per_layer_) {
        return {ErrorCode::RESOURCE_LIMIT, "Tapered wall path limit exceeded."};
    }
    layer.paths_.push_back(std::move(path));
    return {};
}

/**
 * @brief Traces a fitted single bead between nearby opposing section boundaries.
 * @param index Section boundary index.
 * @param origin Translation back to input XY.
 * @param options Nominal bead width and path budget.
 * @param stop Cooperative cancellation.
 * @param recovered Contours already covered by a fitted closed bead.
 * @param layer Destination for narrow-wall paths.
 * @return Failure or NONE.
 */
SliceError AddThinWalls(
    const EdgeIndex&         index,
    glm::dvec2               origin,
    const SliceOptions&      options,
    StopToken                stop,
    const std::vector<bool>& recovered,
    Layer&                   layer) {
    const double width  = options.line_width_;
    const double height = layer.top_z_ - layer.bottom_z_;
    /*
     * The planner preserves a rounded mesh top. Test the gap against the nominal
     * height in that case, then size the actual bead to at least the full height.
     */
    const double minimumGap =
        IsRoundedLayerTop(layer.top_z_, layer.bottom_z_ + options.layer_height_)
            ? options.layer_height_
            : height;
    for (const auto& edge : index.edges_) {
        if (stop.stop_requested()) {
            return {ErrorCode::CANCELLED, "Cancelled while finding narrow features."};
        }

        if (!recovered.empty() && recovered[edge.ring_]) {
            continue;
        }
        const auto   run    = edge.b_ - edge.a_;
        const double length = glm::length(run);
        if (length <= width) {
            continue;
        }
        const auto unit            = run / length;
        const auto normal          = Left(unit);
        const auto low             = glm::min(edge.a_, edge.b_) - glm::dvec2(width);
        const auto high            = glm::max(edge.a_, edge.b_) + glm::dvec2(width);
        bool       budgetExhausted = false;
        VisitEdges(
            index,
            [&](const Bounds& box) {
                return !budgetExhausted && glm::all(glm::lessThanEqual(low, box[1])) &&
                       glm::all(glm::lessThanEqual(box[0], high));
            },
            [&](const Edge& opposite) {
                if (&edge >= &opposite || (!recovered.empty() && recovered[opposite.ring_])) {
                    return;
                }
                const auto   relativeA = opposite.a_ - edge.a_;
                const auto   relativeB = opposite.b_ - edge.a_;
                const auto   opposing  = relativeB - relativeA;
                const double distance  = glm::dot(normal, relativeA);
                if (distance < minimumGap - 1e-10 || distance >= width - kJoin ||
                    glm::dot(unit, opposing) >= 0.0 ||
                    std::abs(glm::dot(normal, opposing)) > kJoin) {
                    return;
                }

                // Restrict the centerline to the shared span, then clip against all other
                // boundaries.
                const glm::dvec2 domain{
                    std::max(0.0, glm::dot(unit, relativeB)),
                    std::min(length, glm::dot(unit, relativeA))};
                if (domain.y - domain.x <= width) {
                    return;
                }
                const auto start     = edge.a_ + normal * (distance * 0.5);
                const auto intervals = Intersect(
                    {domain}, ScanEroded(index, start, unit, distance * 0.5 - kClipSlack));
                const double fitted = std::max(height, distance);
                for (const auto span : intervals) {
                    if (span.y - span.x < width) {
                        continue;
                    }
                    if (layer.paths_.size() >= options.max_paths_per_layer_) {
                        budgetExhausted = true;
                        return;
                    }
                    layer.paths_.push_back({
                        {start + unit * span.x + origin, start + unit * span.y + origin},
                        PathRole::THIN_WALL,
                        fitted,
                        false
                    });
                }
            });
        if (budgetExhausted) {
            return {ErrorCode::RESOURCE_LIMIT, "Thin-wall path limit exceeded."};
        }
    }
    return {};
}

}

/**
 * @brief Computes each wall independently against the original oriented section boundary.
 * @param index Indexed boundaries.
 * @param origin Translation back to original XY.
 * @param options Wall and path limits.
 * @param pitch Spacing between adjacent beads.
 * @param stop Cooperative cancellation.
 * @param layer Wall destination.
 * @return Failure or NONE.
 */
SliceError BuildWalls(
    const EdgeIndex&    index,
    glm::dvec2          origin,
    const SliceOptions& options,
    double              pitch,
    StopToken           stop,
    Layer&              layer) {
    std::vector<Fragment> fragments;
    const double          width = options.line_width_;
    // Certify separation once for every requested wall radius on this section.
    bool separated = true;
    if (layer.contours_.size() > 1 && options.wall_count_ > 0) {
        const double separation = width +
                                  2.0 * static_cast<double>(options.wall_count_ - 1) * pitch +
                                  2.0 * kArcTolerance;
        separated = IsSeparated(index, separation);
    }
    std::vector<Toolpath> direct;
    for (std::size_t wall = 0; wall < options.wall_count_; ++wall) {
        fragments.clear();
        const double radius = width * 0.5 + static_cast<double>(wall) * pitch;
        const auto   role   = wall == 0 ? PathRole::OUTER_WALL : PathRole::INNER_WALL;
        if (OffsetSeparated(layer, radius, width, role, separated, direct)) {
            if (direct.size() > options.max_paths_per_layer_ - layer.paths_.size()) {
                return {ErrorCode::RESOURCE_LIMIT, "Wall path limit exceeded."};
            }
            for (auto& path : direct) {
                layer.paths_.push_back(std::move(path));
            }
            continue;
        }
        for (const auto& contour : layer.contours_) {
            if (stop.stop_requested()) {
                return {ErrorCode::CANCELLED, "Cancelled while offsetting walls."};
            }
            const auto& ring = contour.points_;
            for (std::size_t i = 0; i < ring.size(); ++i) {
                if ((i & 255u) == 0 && stop.stop_requested()) {
                    return {ErrorCode::CANCELLED, "Cancelled while clipping wall edges."};
                }
                const auto a        = ring[i] - origin;
                const auto b        = ring[(i + 1) % ring.size()] - origin;
                const auto before   = ring[(i + ring.size() - 1) % ring.size()] - origin;
                const auto normal   = Left(glm::normalize(b - a));
                const auto previous = Left(glm::normalize(a - before));
                ClipCandidate(index, a + radius * normal, b + radius * normal, radius, fragments);
                AddReflexArc(index, a, previous, normal, radius, fragments);
            }
        }

        if (fragments.empty()) {
            break;
        }
        auto error = Stitch(
            index,
            fragments,
            radius,
            origin,
            width,
            role,
            options.max_paths_per_layer_,
            stop,
            layer);
        if (error.code_ != ErrorCode::NONE) {
            return error;
        }
    }

    if (options.wall_count_ > 0) {
        std::vector<bool> recovered;
        auto              status = TraceThinRings(index, origin, options, stop, layer, recovered);
        if (status.code_ != ErrorCode::NONE) {
            return status;
        }
        status = AddThinWalls(index, origin, options, stop, recovered, layer);
        if (status.code_ != ErrorCode::NONE) {
            return status;
        }
        if (std::any_of(layer.contours_.begin(), layer.contours_.end(), [&](const Contour& ring) {
                if (ring.hole_ || ring.points_.size() != 4) {
                    return false;
                }
                const auto& p = ring.points_;
                return (glm::length(p[1] - p[0]) < width && glm::length(p[3] - p[2]) < width) ||
                       (glm::length(p[2] - p[1]) < width && glm::length(p[0] - p[3]) < width);
            })) {
            const RingIndex   owners(layer.contours_);
            std::vector<bool> occupied(layer.contours_.size());
            for (const auto& path : layer.paths_) {
                const auto id = owners.FindIsland(path.points_.front());
                if (id != kNoContour) {
                    occupied[id] = true;
                }
            }
            for (std::size_t i = 0; i < layer.contours_.size(); ++i) {
                if (!occupied[i]) {
                    status = AddTaper(index, layer.contours_[i], origin, options, layer);
                    if (status.code_ != ErrorCode::NONE) {
                        return status;
                    }
                }
            }
        }
        if (!layer.contours_.empty() && layer.paths_.empty()) {
            layer.has_unresolved_walls_ = true;
        }
    }
    return {};
}

}
