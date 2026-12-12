/**
 * @file path-geometry.cc
 * @brief Adaptive cubic flattening and winding evaluation in horizontal bands.
 */

#include "path-geometry.h"

#include "flatten.h"
#include "coverage-workspace.h"
#include "monotone-intersection.h"
#include "path-subdivision.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <numeric>

namespace XOS::Picasso::Detail {

namespace {

/**
 * @brief Interpolates an edge boundary at a band coordinate.
 * @param edge BandEdge spanning the coordinate.
 * @param y Vertical location.
 * @return Boundary x coordinate.
 */
double EdgeX(const BandEdge& edge, double y) noexcept {
    return std::lerp(
        edge.top_.x_, edge.bottom_.x_, (y - edge.top_.y_) / (edge.bottom_.y_ - edge.top_.y_));
}

/**
 * @brief Adds a segment if it crosses a horizontal scanline.
 * @param edges Destination of the normalized edge.
 * @param from Beginning of the directed segment.
 * @param to End of the directed segment.
 * @param operand Index used to accumulate winding independently.
 */
void AddEdge(std::vector<BandEdge>& edges, Point from, Point to, unsigned operand) {
    if (from.y_ < to.y_) {
        edges.push_back({from, to, 1, operand});
    } else if (from.y_ > to.y_) {
        edges.push_back({to, from, -1, operand});
    }
}

/**
 * @brief Appends polyline edges, closing both open and closed contours for fill.
 * @param edges Destination of normalized edges.
 * @param contours Flattened contours in traversal order.
 * @param operand Index of the path for winding accumulation.
 */
void AppendEdges(
    std::vector<BandEdge>&   edges,
    std::span<const Contour> contours,
    unsigned                 operand) {
    for (const auto& contour : contours) {
        const auto& points = contour.points_;
        if (points.empty()) {
            continue;
        }
        Point previous = points.back();
        for (Point point : points) {
            AddEdge(edges, previous, point, operand);
            previous = point;
        }
    }
}

/**
 * @brief Collects event heights where the left-to-right ordering can change.
 * @param edges All edges sorted by their upper endpoint.
 * @param levels Empty scratch array receiving sorted unique vertical breakpoints.
 */
void FindBands(const std::vector<BandEdge>& edges, std::vector<double>& levels) {
    levels.reserve(edges.size() * 2);

    /*
     * Compare only edges with overlapping vertical intervals. Coincident edges
     * stay in the same crossing group and contribute no extra event.
     */
    for (auto first = edges.begin(); first != edges.end(); ++first) {
        levels.push_back(first->top_.y_);
        levels.push_back(first->bottom_.y_);
        for (auto second = first + 1; second != edges.end() && second->top_.y_ < first->bottom_.y_;
             ++second) {
            if (std::max(first->top_.x_, first->bottom_.x_) <=
                    std::min(second->top_.x_, second->bottom_.x_) ||
                std::max(second->top_.x_, second->bottom_.x_) <=
                    std::min(first->top_.x_, first->bottom_.x_)) {
                continue;
            }
            const double top         = second->top_.y_;
            const double bottom      = std::min(first->bottom_.y_, second->bottom_.y_);
            const double topDelta    = EdgeX(*first, top) - EdgeX(*second, top);
            const double bottomDelta = EdgeX(*first, bottom) - EdgeX(*second, bottom);
            if ((topDelta < 0.0 && bottomDelta > 0.0) || (topDelta > 0.0 && bottomDelta < 0.0)) {
                levels.push_back(std::lerp(top, bottom, topDelta / (topDelta - bottomDelta)));
            }
        }
    }
    std::sort(levels.begin(), levels.end());
    levels.erase(std::unique(levels.begin(), levels.end()), levels.end());
}

/**
 * @brief Tests one fill rule at a position between crossing groups.
 * @param winding Signed number of crossings to the left.
 * @param rule Interior rule.
 * @return Whether the position is inside the operand.
 */
bool IsInside(std::int64_t winding, FillRule rule) noexcept {
    return rule == FillRule::WINDING ? winding != 0 : winding % 2 != 0;
}

/**
 * @brief Emits spans for one band with stable edge order.
 * @param output Accumulated filled trapezoids.
 * @param crossings Active edges paired with their midpoint x, sorted by that x.
 * @param top Upper extent.
 * @param bottom Lower extent.
 * @param firstRule Interior rule of the first path.
 * @param secondRule Interior rule of the second path.
 * @param operation Predicate applied to the two interiors.
 */
void EmitBand(
    std::vector<Trapezoid>&                                output,
    const std::vector<std::pair<double, const BandEdge*>>& crossings,
    double                                                 top,
    double                                                 bottom,
    FillRule                                               firstRule,
    FillRule                                               secondRule,
    PathOperation                                          operation) {
    /*
     * Apply all coincident crossings together so coincident or canceled edges
     * leave no visible boundary. Each closed contour finishes with zero winding.
     */
    std::array<std::int64_t, 2> winding{};
    const BandEdge*             left = nullptr;
    for (auto group = crossings.begin(); group != crossings.end();) {
        auto next = group;
        do {
            const BandEdge& edge = *next->second;
            winding[edge.operand_] += edge.winding_;
            ++next;
        } while (next != crossings.end() && next->first == group->first);

        const bool inside = IncludesPathRegion(
            IsInside(winding[0], firstRule), IsInside(winding[1], secondRule), operation);
        const BandEdge& boundary = *group->second;
        if (inside && left == nullptr) {
            left = &boundary;
        } else if (!inside && left != nullptr) {
            output.push_back(
                {top,
                 bottom,
                 EdgeX(*left, top),
                 EdgeX(boundary, top),
                 EdgeX(*left, bottom),
                 EdgeX(boundary, bottom)});
            left = nullptr;
        }
        group = next;
    }
}

}

/**
 * @brief Detects a single rectangular contour irrespective of starting corner or orientation.
 * @param path Geometry in device coordinates.
 * @return Exact edges for the simple rectangle, if applicable.
 */
std::optional<Trapezoid> FindPathRectangle(const Path& path) noexcept {
    const auto commands = path.Commands();
    if (commands.size() < 4 || commands.size() > 5 || commands[0].verb_ != PathVerb::MOVE ||
        commands[1].verb_ != PathVerb::LINE || commands[2].verb_ != PathVerb::LINE ||
        commands[3].verb_ != PathVerb::LINE ||
        (commands.size() == 5 && commands[4].verb_ != PathVerb::CLOSE)) {
        return std::nullopt;
    }
    const Point a          = commands[0].points_[0];
    const Point b          = commands[1].points_[0];
    const Point c          = commands[2].points_[0];
    const Point d          = commands[3].points_[0];
    const bool  horizontal = a.y_ == b.y_ && b.x_ == c.x_ && c.y_ == d.y_ && d.x_ == a.x_;
    const bool  vertical   = a.x_ == b.x_ && b.y_ == c.y_ && c.x_ == d.x_ && d.y_ == a.y_;
    if (!horizontal && !vertical) {
        return std::nullopt;
    }
    const double left  = std::min(a.x_, c.x_);
    const double right = std::max(a.x_, c.x_);
    return Trapezoid{std::min(a.y_, c.y_), std::max(a.y_, c.y_), left, right, left, right};
}

/**
 * @brief Computes a conservative control hull for a small path in raster coordinates.
 * @param path Input commands with validated coordinates.
 * @return Smallest enclosing half-open integer bounds of the control hull.
 */
RasterBounds PathControlHull(const Path& path) noexcept {
    double left   = 1048576.0;
    double top    = left;
    double right  = -left;
    double bottom = right;
    for (const auto& command : path.Commands()) {
        const std::size_t count = command.PointCount();
        for (std::size_t i = 0; i < count; ++i) {
            const auto point = command.points_[i];
            left             = std::min(left, point.x_);
            top              = std::min(top, point.y_);
            right            = std::max(right, point.x_);
            bottom           = std::max(bottom, point.y_);
        }
    }
    return {
        static_cast<int>(std::floor(left)),
        static_cast<int>(std::floor(top)),
        static_cast<int>(std::ceil(right)),
        static_cast<int>(std::ceil(bottom))};
}

namespace {

/**
 * @brief Resolve edge order between successive event heights.
 * @param edges Normalized edges of one or two operands.
 * @param output Destination for disjoint bands.
 * @param binary Whether two operands contribute winding counts.
 * @param operation Interior selection predicate.
 * @param firstRule First winding convention.
 * @param secondRule Second winding convention.
 * @param workspace Optional bounded scratch storage.
 * @throws std::bad_alloc On allocation failure.
 */
void SweepBands(
    std::vector<BandEdge>&  edges,
    std::vector<Trapezoid>& output,
    bool                    binary,
    PathOperation           operation,
    FillRule                firstRule,
    FillRule                secondRule,
    CoverageWorkspace*      workspace) {
    /*
     * Edge pointers in the active set are formed only after the last insertion.
     * Neither sorting nor the rest of the sweep can reallocate their backing store.
     */
    std::sort(edges.begin(), edges.end(), [](const BandEdge& a, const BandEdge& b) {
        return a.top_.y_ < b.top_.y_;
    });

    /*
     * Heights include all pairwise crossings. Between two consecutive heights
     * midpoint order remains valid throughout the band's open interval.
     */
    std::vector<std::pair<double, const BandEdge*>> active;
    std::vector<double>                             levels;
    if (workspace) {
        levels.swap(workspace->levels_);
        active.swap(workspace->crossings_);
    }
    FindBands(edges, levels);
    output.reserve(edges.size());
    auto start = edges.begin();
    for (std::size_t index = 1; index < levels.size(); ++index) {
        const double top    = levels[index - 1];
        const double bottom = levels[index];
        const double middle = std::midpoint(top, bottom);
        std::erase_if(
            active, [top](const auto& crossing) { return crossing.second->bottom_.y_ <= top; });
        while (start != edges.end() && start->top_.y_ <= top) {
            if (start->bottom_.y_ > top) {
                active.emplace_back(0.0, &*start);
            }
            ++start;
        }
        for (auto& [position, edge] : active) {
            position = EdgeX(*edge, middle);
        }
        /*
         * Adjacent bands usually retain their left-to-right order. For a single
         * interval a strict comparison also preserves the order of tied edges.
         */
        if (active.size() == 2) {
            if (active[1].first < active[0].first) {
                std::swap(active[0], active[1]);
            }
            /*
             * Two distinct crossings of a single closed fill enclose exactly
             * one interval for both winding and parity. Coincident crossings
             * cancel. A binary predicate still needs both operand counts.
             */
            if (!binary && operation == PathOperation::UNION) {
                if (active[0].first != active[1].first) {
                    const auto& left  = *active[0].second;
                    const auto& right = *active[1].second;
                    output.push_back(
                        {top,
                         bottom,
                         EdgeX(left, top),
                         EdgeX(right, top),
                         EdgeX(left, bottom),
                         EdgeX(right, bottom)});
                }
                continue;
            }
        } else if (active.size() > 2) {
            std::sort(active.begin(), active.end(), [](const auto& a, const auto& b) {
                return a.first < b.first;
            });
        }
        EmitBand(output, active, top, bottom, firstRule, secondRule, operation);
    }
    /*
     * Drop all borrowed edge addresses before returning any storage to the canvas.
     * Large jobs release their allocations at scope exit.
     */
    if (workspace) {
        active.clear();
        if (active.capacity() <= 128) {
            active.swap(workspace->crossings_);
        }
        if (levels.capacity() <= 1024) {
            levels.clear();
            levels.swap(workspace->levels_);
        }
        if (edges.capacity() <= 512) {
            edges.clear();
            edges.swap(workspace->bands_);
        }
    }
}

}

/**
 * @brief Sweep already flattened contours without repeating curve subdivision.
 * @param contours Nonempty point chains in device space.
 * @param rule Interior rule shared by all contours.
 * @return Disjoint monotone bands split at vertices and crossings.
 * @throws std::bad_alloc When sweep storage cannot grow.
 */
std::vector<Trapezoid> TessellateContours(std::span<const Contour> contours, FillRule rule) {
    std::vector<Trapezoid> output;
    if (contours.size() == 1) {
        const auto& points = contours.front().points_;
        if (const auto range = FindMonotoneRange(points)) {
            if (TessellateMonotone(points, *range, output)) {
                return output;
            }
        }
    }
    /*
     * Reserve once before normalizing all contours into a single winding sweep.
     */
    std::size_t count = 0;
    for (const auto& contour : contours) {
        count += contour.points_.size();
    }
    std::vector<BandEdge> edges;
    edges.reserve(count);
    AppendEdges(edges, contours, 0);
    SweepBands(edges, output, false, PathOperation::UNION, rule, FillRule::WINDING, nullptr);
    return output;
}

/**
 * @brief Evaluates path coverage geometry before any pixels are changed.
 * @param first First operand.
 * @param second Second operand, or null for a single-path fill.
 * @param operation Set predicate.
 * @param firstRule Interior rule for the first operand.
 * @param secondRule Interior rule for the second operand.
 * @param tolerance Minimum accepted bound is 1/65536 path units.
 * @param workspace Optional reusable canvas scratch for a single filled path.
 * @param alignCoverage Whether a single operand is being scanned for analytic CPU coverage.
 * @return Nonoverlapping filled trapezoids in band order.
 */
std::vector<Trapezoid> Tessellate(
    const Path&        first,
    const Path*        second,
    PathOperation      operation,
    FillRule           firstRule,
    FillRule           secondRule,
    double             tolerance,
    CoverageWorkspace* workspace,
    bool               alignCoverage) {
    /*
     * Sort by activation height so each edge enters the active list once.
     */
    std::vector<BandEdge>  edges;
    std::vector<Trapezoid> output;
    if (second != nullptr) {
        std::shared_ptr<const PathSubdivision> firstOwner, secondOwner;
        std::vector<Contour>                   firstScratch, secondScratch;
        const auto contours = PathSubdivision::Get(first, tolerance, firstOwner, firstScratch);
        const auto other    = PathSubdivision::Get(*second, tolerance, secondOwner, secondScratch);
        if (operation == PathOperation::INTERSECTION && contours.size() == 1 && other.size() == 1) {
            const auto& a      = contours.front().points_;
            const auto& b      = other.front().points_;
            const auto  rangeA = firstOwner && firstOwner->tolerance_ == tolerance
                                     ? firstOwner->range_
                                     : FindMonotoneRange(a);
            if (rangeA) {
                const auto rangeB = secondOwner && secondOwner->tolerance_ == tolerance
                                        ? secondOwner->range_
                                        : FindMonotoneRange(b);
                if (rangeB) {
                    return IntersectMonotone(a, b, *rangeA, *rangeB);
                }
            }
        }
        AppendEdges(edges, contours, 0);
        AppendEdges(edges, other, 1);
    } else {
        std::vector<Contour> contours;
        if (workspace) {
            contours.swap(workspace->contours_);
            output.swap(workspace->spans_);
        }
        FlattenPath(
            first,
            tolerance,
            contours,
            alignCoverage ? CurveSampling::COVERAGE : CurveSampling::GEOMETRY);
        bool finished = false;
        if (contours.size() == 1 && IncludesPathRegion(true, false, operation) &&
            contours.front().points_.size() >= 8) {
            const auto& points = contours.front().points_;
            if (const auto range = FindMonotoneRange(points)) {
                finished = TessellateMonotone(points, *range, output);
            }
        }
        if (!finished) {
            std::size_t count = 0;
            for (const auto& contour : contours) {
                count += contour.points_.size();
            }
            if (workspace) {
                edges.swap(workspace->bands_);
            }
            edges.reserve(count);
            AppendEdges(edges, contours, 0);
        }
        /*
         * Boolean operations frequently produce a small set of separate loops.
         * Bound the combined capacity so that a single large outline cannot pin
         * all of its vertex allocations on this canvas.
         */
        if (workspace && contours.capacity() <= 16) {
            std::size_t remaining = 512;
            for (const auto& contour : contours) {
                if (contour.points_.capacity() > remaining) {
                    remaining = 0;
                    break;
                }
                remaining -= contour.points_.capacity();
            }
            if (remaining != 0) {
                contours.swap(workspace->contours_);
            }
        }
        if (finished) {
            return output;
        }
    }
    SweepBands(edges, output, second != nullptr, operation, firstRule, secondRule, workspace);
    return output;
}

}
