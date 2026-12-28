/**
 * @file edge-circle.cc
 * @brief Locates bounded circular edges and measures edge middle offsets.
 * @details Adapted from SolidCraft surface_kind, body and solidcore-ops measure. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "body-query.h"
#include "face-index.h"

#include "solid/curve/recognition.h"
#include "solid/nurbs/homogeneous.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid {

/**
 * @brief Caches the vertex and quarter-edge span used for interactive picks.
 * @return Finite positive model size with a unit fallback.
 */
double Detail::FaceIndex::PickSize() const {
    std::call_once(pick_once_, [this] {
        const auto& shell = body_.Shell();
        glm::dvec3  low(std::numeric_limits<double>::infinity()), high = -low;
        const auto  add = [&](glm::dvec3 point) {
            low  = glm::min(low, point);
            high = glm::max(high, point);
        };
        for (auto vertex : shell.vertices_) {
            add(vertex);
        }
        if (shell.geometry_) {
            for (const auto& curve : shell.geometry_->curves_) {
                if (!curve) {
                    continue;
                }
                const auto limits = curve->Space().Range();
                for (int i = 1; i < 4; ++i) {
                    const auto p = curve->Point(limits.x + (limits.y - limits.x) * i / 4.);
                    if (p && Finite(*p)) {
                        add(*p);
                    }
                }
            }
        }
        const double size = glm::distance(low, high);
        if (size > 0. && std::isfinite(size)) {
            pick_size_ = size;
        }
    });
    return pick_size_;
}

/**
 * @brief Shares the index's scale estimate with operations using model-relative tolerances.
 * @return Positive sample size or zero for an empty query.
 */
double BodyQuery::PickSize() const {
    return index_ ? index_->PickSize() : 0.;
}

/**
 * @brief Reads a circular edge with its original direction and endpoints.
 * @param edge Native edge number.
 * @return Oriented circle and sweep, absent for a line or unresolved arc.
 */
std::optional<CirclePick> BodyQuery::EdgeCircle(std::size_t edge) const {
    if (!index_) {
        return {};
    }
    const auto& geometry = index_->body_.Shell().geometry_;
    if (!geometry || edge >= geometry->curves_.size() || !geometry->curves_[edge]) {
        return {};
    }
    const auto& curve = *geometry->curves_[edge];
    if (curve.Space().Degree() < 2 && curve.Controls().size() == 2) {
        return {};
    }
    const auto range = curve.Space().Range();
    const auto start = curve.Point(range.x), end = curve.Point(range.y);
    if (!start || !end) {
        return {};
    }

    // Prefer the kernel's analytic classification before the record-level sample test.
    if (const auto arc = RecognizeCircle(curve)) {
        return CirclePick{
            arc->center_, arc->axis_, arc->radius_, *start, *end, arc->end_ - arc->start_};
    }
    const double               tol = std::max(index_->PickSize() * 1.e-7, 1.e-9) * 100.;
    std::array<glm::dvec3, 25> points;
    for (int i = 0; i <= 24; ++i) {
        const auto p = curve.Point(range.x + (range.y - range.x) * i / 24.);
        if (!p) {
            return {};
        }
        points[i] = *p;
    }

    const bool   closed = glm::distance(points.front(), points.back()) <= tol;
    const auto   a      = points[closed ? 6 : 0];
    const auto   u = points[12] - a, v = points[closed ? 18 : 24] - a;
    const auto   w  = glm::cross(u, v);
    const double uu = glm::dot(u, u), vv = glm::dot(v, v), ww = glm::dot(w, w);
    if (!(ww > uu * vv * 1.e-16)) {
        return {};
    }
    const auto center = a + glm::cross(v * uu - u * vv, w) * (1. / (2. * ww));
    auto       axis   = w / std::sqrt(ww);
    const auto radius = glm::distance(center, a);
    if (!(std::isfinite(radius) && radius > tol && Detail::Finite(axis))) {
        return {};
    }
    for (auto p : points) {
        if (std::abs(glm::distance(p, center) - radius) > tol ||
            std::abs(glm::dot(p - center, axis)) > tol) {
            return {};
        }
    }

    // Unwrap successive turns so an arc crossing zero retains its direction.
    constexpr double pi = std::numbers::pi;
    const auto       x  = (points.front() - center) / glm::length(points.front() - center),
               y        = glm::cross(axis, x);
    double last = 0., angle = 0.;
    for (std::size_t i = 1; i < points.size(); ++i) {
        const auto d    = points[i] - center;
        double     turn = std::atan2(glm::dot(d, y), glm::dot(d, x));
        if (turn < 0.) {
            turn += 2. * pi;
        }
        const double delta = turn - last;
        angle += delta < -pi ? delta + 2. * pi : delta > pi ? delta - 2. * pi : delta;
        last = turn;
    }
    if (angle < 0.) {
        axis  = -axis;
        angle = -angle;
    }
    if (!std::isfinite(angle)) {
        return {};
    }
    return CirclePick{
        center, axis, radius, *start, *end, closed ? 2. * pi : std::min(angle, 2. * pi)};
}

/**
 * @brief Measures the middle of an edge against the trimmed faces of another body.
 * @param edge Edge on this snapshot.
 * @param other Target snapshot with prepared face queries.
 * @return Least distance without a search radius, absent if unresolved.
 */
std::optional<double> BodyQuery::EdgeMiddleOffset(std::size_t edge, const BodyQuery& other)
    const noexcept {
    if (!index_ || !other.index_) {
        return {};
    }
    const auto point = index_->body_.Shell().EdgePoint(edge, .5);
    if (!point) {
        return {};
    }
    const auto& target = *other.index_;
    double      best   = std::numeric_limits<double>::infinity();
    for (std::size_t face = 0; face < target.normals_.size(); ++face) {
        if (!target.Exact(face)) {
            return {};
        }
        const auto distance = glm::distance(*point, target.Foot(face, *point));
        if (!std::isfinite(distance)) {
            return {};
        }
        best = std::min(best, distance);
    }
    return std::isfinite(best) ? std::optional(best) : std::nullopt;
}

}
