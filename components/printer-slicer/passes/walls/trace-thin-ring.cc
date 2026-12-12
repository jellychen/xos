/**
 * @file
 * @brief Fits a variable-width closed extrusion inside a thin annular section.
 */

#include "trace-thin-ring.h"

#include "../../geometry/ring-index.h"
#include "../../geometry/segment-distance.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace XOS::PrinterSlicer::Detail {

namespace {

/**
 * @brief Cyclic vertices sorted by polar angle around the hole's interior.
 */
using Rays = std::vector<std::pair<double, glm::dvec2>>;

/**
 * @brief Length slack for clearance calculations in local coordinates, in millimeters.
 */
constexpr double kClearanceSlack = 1e-9;

/**
 * @brief Certifies convexity and builds the boundary's angular order.
 * @param contour Source ring in input coordinates.
 * @param center Common center in input coordinates.
 * @param rays Destination angular vertices in the center's frame.
 * @return False if the ring is not convex.
 */
bool OrderRays(const Contour& contour, glm::dvec2 center, Rays& rays) {
    const auto& points = contour.points_;
    rays.reserve(points.size());
    for (std::size_t i = 0; i < points.size(); ++i) {
        const auto   a        = points[i];
        const auto   previous = points[(i + points.size() - 1) % points.size()];
        const auto   next     = points[(i + 1) % points.size()];
        const double turn     = Cross(a - previous, next - a);
        if (contour.hole_ ? turn > 0.0 : turn < 0.0) {
            return false;
        }
        const auto offset = a - center;
        rays.emplace_back(std::atan2(offset.y, offset.x), offset);
    }
    std::sort(
        rays.begin(), rays.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    return true;
}

/**
 * @brief Intersects a ray with the boundary edge bracketing its polar angle.
 * @param ring Boundary vertices in increasing angular order around the ray origin.
 * @param angle Direction's polar angle in radians.
 * @param direction Ray's unit direction.
 * @param cursor Active edge endpoint, advanced by monotonically increasing angles.
 * @return Distance along the ray to the ring, in millimeters.
 */
double IntersectRay(const Rays& ring, double angle, glm::dvec2 direction, std::size_t& cursor) {
    while (cursor < ring.size() && ring[cursor].first < angle) {
        ++cursor;
    }
    const auto a    = ring[(cursor + ring.size() - 1) % ring.size()].second;
    const auto b    = ring[cursor % ring.size()].second;
    const auto edge = b - a;
    return Cross(a, edge) / Cross(direction, edge);
}

/**
 * @brief Traces polar bisectors and certifies the bead clearance along each segment.
 * @param section Indexed layer boundaries.
 * @param origin Offset to input coordinates.
 * @param options Bead width and path budget.
 * @param stop Cooperative cancellation.
 * @param hole The sole hole belonging to this island.
 * @param outer Its exterior contour.
 * @param layer Destination for a complete fitted wall.
 * @return Failure or NONE.
 */
SliceError TraceThinRing(
    const EdgeIndex&    section,
    glm::dvec2          origin,
    const SliceOptions& options,
    StopToken           stop,
    const Contour&      hole,
    const Contour&      outer,
    Layer&              layer) {
    // A convex hole's vertex mean is a common interior ray origin for both rings.
    const auto reference = hole.points_.front();
    glm::dvec2 sum(0.0);
    for (const auto point : hole.points_) {
        sum += point - reference;
    }
    const auto center = reference + sum / static_cast<double>(hole.points_.size());
    Rays       inside;
    Rays       outside;
    if (!OrderRays(hole, center, inside) || !OrderRays(outer, center, outside)) {
        return {};
    }

    // At every boundary vertex angle one of the bracketing edges changes. Between
    // consecutive angles, the centerline chord stays in the same linear-sided band.
    const double width  = options.line_width_;
    const double height = layer.top_z_ - layer.bottom_z_;
    Toolpath     path{{}, PathRole::THIN_WALL, 0.0, true};
    path.points_.reserve(inside.size() + outside.size());
    std::size_t innerEdge   = 0;
    std::size_t outerEdge   = 0;
    std::size_t i           = 0;
    std::size_t j           = 0;
    const auto  localCenter = center - origin;
    while (i < inside.size() || j < outside.size()) {
        if (stop.stop_requested()) {
            return {ErrorCode::CANCELLED, "Cancelled while tracing a thin ring."};
        }
        const bool takeInner =
            j == outside.size() || (i < inside.size() && inside[i].first <= outside[j].first);
        const auto& [angle, vector] = takeInner ? inside[i++] : outside[j++];
        const auto   direction      = glm::normalize(vector);
        const double inner          = IntersectRay(inside, angle, direction, innerEdge);
        const double outerRadius    = IntersectRay(outside, angle, direction, outerEdge);
        if (!(inner > 0.0 && outerRadius - inner >= height && outerRadius - inner < width)) {
            return {};
        }
        const auto point = localCenter + direction * ((inner + outerRadius) * 0.5);
        if (path.points_.empty() || glm::length(point - path.points_.back()) > kClearanceSlack) {
            path.points_.push_back(point);
        }
    }
    if (path.points_.size() > 1 &&
        glm::length(path.points_.back() - path.points_.front()) <= kClearanceSlack) {
        path.points_.pop_back();
    }
    if (path.points_.size() < 3) {
        return {};
    }

    // Certify whole segments, not only radial samples. The omitted gaps can be
    // smaller near polygon corners than at either of the adjacent radial samples.
    path.segment_widths_.reserve(path.points_.size());
    for (std::size_t k = 0; k < path.points_.size(); ++k) {
        if (stop.stop_requested()) {
            return {ErrorCode::CANCELLED, "Cancelled while checking thin-ring clearance."};
        }
        const auto   a      = path.points_[k];
        const auto   b      = path.points_[(k + 1) % path.points_.size()];
        const double fitted = FittedBeadWidth(section, a, b, width);
        if (fitted < height || !Contains(section, (a + b) * 0.5)) {
            return {};
        }
        path.width_ = std::max(path.width_, fitted);
        path.segment_widths_.push_back(fitted);
    }

    if (layer.paths_.size() >= options.max_paths_per_layer_) {
        return {ErrorCode::RESOURCE_LIMIT, "Thin-ring path limit exceeded."};
    }
    for (auto& point : path.points_) {
        point += origin;
    }
    layer.paths_.push_back(std::move(path));
    return {};
}

}

/**
 * @brief Computes the largest local bead that stays clear of every nearby edge.
 * @param section Model's indexed boundaries.
 * @param a First local centerline endpoint.
 * @param b Second local centerline endpoint.
 * @param maximum Nominal bead width in millimeters.
 * @return Fitted width in millimeters.
 */
double FittedBeadWidth(const EdgeIndex& section, glm::dvec2 a, glm::dvec2 b, double maximum) {
    const auto radius    = glm::dvec2(maximum * 0.5);
    const auto low       = glm::min(a, b) - radius;
    const auto high      = glm::max(a, b) + radius;
    double     clearance = maximum * maximum * 0.25;
    VisitEdges(
        section,
        [&](const Bounds& box) {
            return glm::all(glm::lessThanEqual(low, box[1])) &&
                   glm::all(glm::lessThanEqual(box[0], high));
        },
        [&](const Edge& edge) {
            if (glm::all(glm::lessThanEqual(low, glm::max(edge.a_, edge.b_))) &&
                glm::all(glm::lessThanEqual(glm::min(edge.a_, edge.b_), high))) {
                clearance = std::min(clearance, SegmentDistanceSquared(a, b, edge.a_, edge.b_));
            }
        });
    return 2.0 * std::sqrt(clearance) - kClearanceSlack;
}

/**
 * @brief Recovers each narrow convex annulus whose nominal walls vanished.
 * @param section Indexed layer boundaries.
 * @param origin Translation from local XY back to input coordinates.
 * @param options Bead dimensions and path budget.
 * @param stop Cooperative cancellation.
 * @param layer Layer containing the source boundaries and existing nominal paths.
 * @param recovered Rings represented by the resulting annulus paths.
 * @return Failure or NONE.
 */
SliceError TraceThinRings(
    const EdgeIndex&    section,
    glm::dvec2          origin,
    const SliceOptions& options,
    StopToken           stop,
    Layer&              layer,
    std::vector<bool>&  recovered) {
    const auto& contours = layer.contours_;
    // A two-boundary section containing one occupied annulus needs no island search.
    if (contours.size() < 2 || (contours.size() == 2 && !layer.paths_.empty()) ||
        std::none_of(
            contours.begin(), contours.end(), [](const auto& ring) { return ring.hole_; })) {
        return {};
    }
    const RingIndex rings(contours);
    if (!rings.IsValid()) {
        return {ErrorCode::INVALID_CONTOUR, "Unable to locate a thin-wall island."};
    }

    std::vector<std::size_t> parents(contours.size(), kNoContour);
    std::vector<std::size_t> holeCounts(contours.size(), 0);
    for (std::size_t i = 0; i < contours.size(); ++i) {
        if (!contours[i].hole_) {
            continue;
        }
        const auto parent = rings.FindContaining(contours[i].points_.front(), i);
        if (parent != kNoContour && !contours[parent].hole_) {
            parents[i] = parent;
            ++holeCounts[parent];
        }
    }

    // Never add a full annular bead to an island that already has a nominal wall.
    std::vector<bool> occupied(contours.size());
    for (const auto& path : layer.paths_) {
        const auto island = rings.FindIsland(path.points_.front());
        if (island != kNoContour) {
            occupied[island] = true;
        }
    }

    for (std::size_t i = 0; i < contours.size(); ++i) {
        const auto parent = parents[i];
        if (parent == kNoContour || holeCounts[parent] != 1 || occupied[parent]) {
            continue;
        }
        const auto before = layer.paths_.size();
        const auto status =
            TraceThinRing(section, origin, options, stop, contours[i], contours[parent], layer);
        if (status.code_ != ErrorCode::NONE) {
            return status;
        }
        if (layer.paths_.size() != before) {
            if (recovered.empty()) {
                recovered.resize(contours.size(), false);
            }
            recovered[i] = recovered[parent] = true;
        }
    }
    return {};
}

}
