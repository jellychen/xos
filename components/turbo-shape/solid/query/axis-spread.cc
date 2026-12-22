/**
 * @file axis-spread.cc
 * @brief Samples trimmed faces about a rotation axis with bounded grid storage.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "axis-spread.h"
#include "body-query.h"
#include "solid/affine/orthogonal.h"
#include "solid/nurbs/homogeneous.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>

namespace XOS::TS::Solid {

/**
 * @brief Measures radial spread, uncovered angle and normal lean of selected faces.
 * @param body Original solid.
 * @param faces Selected face indices.
 * @param axis Measurement axis.
 * @return Sampled statistics or no value on invalid geometry.
 */
std::optional<AxisSpread>
FacesAboutAxis(const Body& body, std::span<const std::size_t> faces, const RotationAxis& axis) {
    if (!body || faces.empty() || !Detail::Finite(axis.origin_)) {
        return {};
    }
    auto       k = axis.direction_;
    glm::dvec3 x(0.), y;
    if (!Detail::OrthogonalFrame(k, x, y)) {
        return {};
    }
    constexpr double    turn = 2. * std::numbers::pi;
    const BodyQuery     query(body);
    const auto&         shell = body.Shell();
    const auto&         g     = shell.geometry_;
    const auto          tol   = std::max(2. * ZoneTolerance(), g ? g->uncertainty_ : 0.);
    AxisSpread          result{std::numeric_limits<double>::infinity(), 0., turn, 0.};
    std::vector<double> angles;
    const auto          add = [&](glm::dvec3 point) {
        const auto w = point - axis.origin_;
        const auto r = glm::length(glm::cross(k, w));
        if (!std::isfinite(r)) {
            return false;
        }
        result.near_ = std::min(result.near_, r);
        result.far_  = std::max(result.far_, r);
        if (r > 1.e-12 * std::max(1., glm::length(w))) {
            auto angle = std::atan2(glm::dot(w, y), glm::dot(w, x));
            angles.push_back(angle < 0. ? angle + turn : angle);
        }
        return true;
    };
    for (auto f : faces) {
        if (f >= shell.faces_.size()) {
            return {};
        }
        const auto edges = body.FaceEdgeIndices(f);
        if (angles.empty()) {
            angles.reserve(97 * edges.size() + 169);
        }
        for (auto edge : edges) {
            const auto* curve = g && g->curves_[edge] ? &*g->curves_[edge] : nullptr;
            const auto  range = curve ? curve->Space().Range() : glm::dvec2(0., 1.);
            for (unsigned i = 0; i <= 96; ++i) {
                const auto t = range.x + (range.y - range.x) * double(i) / 96.;
                const auto p = curve ? curve->Point(t) : shell.EdgePoint(edge, t);
                if (!p || !add(*p)) {
                    return {};
                }
            }
        }
        auto        bounds  = query.UVBounds(f);
        const auto* support = g ? &g->surfaces_[f] : nullptr;
        if (!bounds && g && g->ball_) {
            const auto& range = support->Domain().range_;
            if (range[0] && range[1]) {
                bounds = std::array{*range[0], *range[1]};
            }
        }
        if (!bounds) {
            return {};
        }
        const auto at = [](glm::dvec2 r, unsigned i) {
            return r.x + (r.y - r.x) * double(i) / 12.;
        };
        const bool full = support && (support->ControlNet() || g->ball_);
        for (unsigned i = 0; i <= 12; ++i) {
            for (unsigned j = 0; j <= 12; ++j) {
                const glm::dvec2 uv{at((*bounds)[0], i), at((*bounds)[1], j)};
                const auto       p = shell.FacePoint(f, uv);
                if (!p) {
                    return {};
                }
                const auto hit = full ? p : query.PointOnFace(f, *p, tol);
                if (!hit) {
                    continue;
                }
                if (!add(*hit)) {
                    return {};
                }
                auto n = query.FaceNormal(f, uv);
                if (n && Detail::Unitize(*n)) {
                    result.lean_ = std::max(result.lean_, std::abs(glm::dot(*n, k)));
                }
            }
        }
    }
    if (!std::isfinite(result.near_)) {
        return {};
    }
    if (!angles.empty()) {
        std::sort(angles.begin(), angles.end());
        result.gap_ = angles.front() + turn - angles.back();
        for (std::size_t i = 1; i < angles.size(); ++i) {
            result.gap_ = std::max(result.gap_, angles[i] - angles[i - 1]);
        }
    }
    return result;
}

}
