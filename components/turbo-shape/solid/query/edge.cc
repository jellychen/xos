/**
 * @file edge.cc
 * @brief Samples native edge curves and locates convex spans.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#include "body-query.h"

#include "face-index.h"

#include "solid/curve/closest.h"
#include "solid/nurbs/homogeneous.h"
#include "solid/topo/edge-pick.h"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <numeric>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid {

/**
 * @brief Reads the edge's native parameter limits.
 * @param edge Edge index in the snapshot.
 * @return Native interval or no value for a missing edge.
 */
std::optional<glm::dvec2> BodyQuery::EdgeInterval(std::size_t edge) const noexcept {
    if (!index_ || edge >= index_->body_.Shell().edges_.size()) {
        return {};
    }
    const auto& g = index_->body_.Shell().geometry_;
    if (g && g->curves_[edge]) {
        return g->curves_[edge]->Space().Range();
    }
    return glm::dvec2(0., 1.);
}

/**
 * @brief Evaluates position and tangent with respect to the native parameter.
 * @param edge Edge index in the snapshot.
 * @param t Native edge parameter.
 * @return Position and derivative or no value outside the interval.
 */
std::optional<std::pair<glm::dvec3, glm::dvec3>> BodyQuery::EdgeAt(std::size_t edge, double t)
    const noexcept {
    const auto range = EdgeInterval(edge);
    if (!range || !(t >= range->x && t <= range->y)) {
        return {};
    }
    const auto& shell = index_->body_.Shell();
    if (const auto& g = shell.geometry_; g && g->curves_[edge]) {
        const auto jet = g->curves_[edge]->Jet(t, 1, t == range->y);
        if (!jet) {
            return {};
        }
        return std::pair{(*jet)[0], (*jet)[1]};
    }
    const auto ends = *index_->body_.EdgeVertices(edge);
    const auto a = shell.vertices_[ends.x], b = shell.vertices_[ends.y];
    return std::pair{(1. - t) * a + t * b, b - a};
}

/**
 * @brief Samples edges by midpoint sag and endpoint tangent turn.
 * @param edge Edge index in the snapshot.
 * @param sag Requested chord sag in model units.
 * @return Ordered samples or no value on failure. The sag test is not an enclosure.
 */
std::optional<std::vector<std::pair<double, glm::dvec3>>> BodyQuery::EdgePoints(
    std::size_t edge,
    double      sag) const {
    const auto range = EdgeInterval(edge);
    if (!range || !(sag >= 0. && std::isfinite(sag))) {
        return {};
    }
    const auto a = EdgeAt(edge, range->x), b = EdgeAt(edge, range->y);
    if (!a || !b) {
        return {};
    }
    std::vector<std::pair<double, glm::dvec3>> points;
    points.reserve(2);
    points.emplace_back(range->x, a->first);
    const auto& g = index_->body_.Shell().geometry_;
    if (!g || !g->curves_[edge]) {
        points.emplace_back(range->y, b->first);
        return points;
    }
    const double turn = std::cos(.1 * std::numbers::pi);
    sag               = std::max(1.e-12, sag);
    /*
     * Share evaluated midpoints between children. Bound both recursion and
     * output size even for stationary tangents and nearly closed spans.
     */
    const auto split = [&](const auto& self,
                           double      lo,
                           const auto& left,
                           double      hi,
                           const auto& right,
                           unsigned    depth) -> bool {
        const double mid = std::midpoint(lo, hi);
        const auto   m   = EdgeAt(edge, mid);
        if (!m) {
            return false;
        }
        const auto   chord  = right.first - left.first;
        const double length = glm::length(chord);
        const double gap    = length == 0.
                                  ? glm::distance(m->first, left.first)
                                  : glm::length(glm::cross(m->first - left.first, chord)) / length;
        const double scale  = glm::length(left.second) * glm::length(right.second);
        if (gap > sag || scale == 0. || glm::dot(left.second, right.second) < turn * scale ||
            (depth == 0 && length <= sag)) {
            if (depth >= 16 || !(lo < mid && mid < hi)) {
                return false;
            }
            return self(self, lo, left, mid, *m, depth + 1) &&
                   self(self, mid, *m, hi, right, depth + 1);
        }
        if (points.size() >= 4096) {
            return false;
        }
        points.emplace_back(hi, right.first);
        return true;
    };
    if (!split(split, range->x, *a, range->y, *b, 0)) {
        return {};
    }
    return points;
}

/**
 * @brief Finds the closest point on the bounded edge.
 * @param edge Edge index in the snapshot.
 * @param point Finite world position.
 * @return Distance in model units or no value when unresolved.
 */
std::optional<double> BodyQuery::EdgeDistance(std::size_t edge, glm::dvec3 point) const {
    if (!index_) {
        return {};
    }
    const auto result = ClosestEdgePoint(index_->body_, edge, point);
    if (!result) {
        return {};
    }
    return result->distance_;
}

/**
 * @brief Selects outward convex spans by the dihedral angle.
 * @param angle Minimum angle in radians from zero to pi.
 * @param accept Nonnegative distance tolerance in model units.
 * @return Sampled intervals above the threshold in edge order.
 */
std::vector<EdgeSpan> BodyQuery::SharpConvexEdges(double angle, double accept) const {
    std::vector<EdgeSpan> spans;
    if (!index_ ||
        !(angle > 0. && angle < std::numbers::pi && accept >= 0. && std::isfinite(accept))) {
        return spans;
    }
    const auto& body  = index_->body_;
    const auto& shell = body.Shell();
    const auto  limit = std::cos(angle);
    for (std::size_t e = 0; e < shell.edges_.size(); ++e) {
        const auto faces = *body.EdgeFaces(e);
        const auto range = *EdgeInterval(e);
        if (faces.x == faces.y) {
            continue;
        }
        const auto sharp = [&](double t) {
            const auto sample = EdgeAt(e, t);
            if (!sample) {
                return false;
            }
            const auto& [p, v] = *sample;
            const auto normal  = [&](unsigned face) -> std::optional<glm::dvec3> {
                if (index_->Plane(face)) {
                    return index_->normals_[face];
                }
                const auto uv = FaceUV(face, p, accept);
                return uv ? FaceNormal(face, *uv) : std::nullopt;
            };
            const auto a = normal(faces.x), b = normal(faces.y);
            return a && b && glm::dot(*a, *b) < limit && glm::dot(glm::cross(*a, *b), v) > 0.;
        };
        /*
         * Straight edges between planes have a constant dihedral angle.
         * Curved edges use SolidCore's sixteen cells and midpoint transitions.
         */
        if (index_->Plane(faces.x) && index_->Plane(faces.y) &&
            (!shell.geometry_ || !shell.geometry_->curves_[e])) {
            if (sharp(std::midpoint(range.x, range.y))) {
                spans.emplace_back(e, range);
            }
            continue;
        }
        std::optional<double> begin;
        for (int i = 0; i <= 16; ++i) {
            const double t        = std::lerp(range.x, range.y, std::clamp(i / 16., .001, .999));
            const double boundary = std::lerp(range.x, range.y, std::max(0., (i - .5) / 16.));
            const bool   active   = sharp(t);
            if (active && !begin) {
                begin = boundary;
            }
            if (begin && (!active || i == 16)) {
                spans.emplace_back(e, glm::dvec2(*begin, active ? range.y : boundary));
                begin.reset();
            }
        }
    }
    return spans;
}

/**
 * @brief Tests proximity to a subset of bounded edge intervals.
 * @param spans Edge indices and increasing native ranges.
 * @param point Finite world position.
 * @param margin Positive distance in model units.
 * @return True when a resolved interval is within the positive margin.
 */
bool BodyQuery::PointNearEdges(std::span<const EdgeSpan> spans, glm::dvec3 point, double margin)
    const {
    if (!index_ || !(margin > 0. && std::isfinite(margin)) || !Detail::Finite(point)) {
        return false;
    }
    for (const auto& [e, span] : spans) {
        const auto range = EdgeInterval(e);
        if (!range || !(range->x <= span.x && span.x < span.y && span.y <= range->y)) {
            continue;
        }
        if (span == *range) {
            const auto distance = EdgeDistance(e, point);
            if (distance && *distance <= margin) {
                return true;
            }
            continue;
        }
        const auto& g = index_->body_.Shell().geometry_;
        if (g && g->curves_[e]) {
            const auto piece = g->curves_[e]->Segment(span.x, span.y);
            if (piece) {
                const auto p = ClosestPoint(*piece, point);
                if (p && p->distance_ <= margin) {
                    return true;
                }
            }
        } else {
            const auto a = EdgeAt(e, span.x), b = EdgeAt(e, span.y);
            if (!a || !b) {
                continue;
            }
            const auto   v = b->first - a->first;
            const double t = std::clamp(glm::dot(point - a->first, v) / glm::dot(v, v), 0., 1.);
            if (glm::distance(point, a->first + t * v) <= margin) {
                return true;
            }
        }
    }
    return false;
}

}
