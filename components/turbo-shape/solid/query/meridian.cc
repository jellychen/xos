/**
 * @file meridian.cc
 * @brief Checks the full axial extent of each candidate in two perpendicular planes.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "meridian.h"
#include "solid/affine/orthogonal.h"
#include "solid/nurbs/homogeneous.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <numbers>

namespace XOS::TS::Solid {

namespace Detail {
/**
 * @brief Collects the corners of the tight solid box.
 * @param body Immutable source.
 * @return Corners or no value on a failed bound.
 */
std::optional<AxisExtent> AxisCorners(const Body& body) {
    const auto bounds = body.Bounds(1.e-9, false);
    if (!bounds) {
        return {};
    }
    const auto& [a, b] = *bounds;
    AxisExtent result;
    for (unsigned i = 0; i < 8; ++i) {
        result[i] = {i & 4 ? b.x : a.x, i & 2 ? b.y : a.y, i & 1 ? b.z : a.z};
    }
    return result;
}

/**
 * @brief Constructs the analytic meridians when the cutting plane contains the axis.
 * @param s Analytic support.
 * @param o Plane origin.
 * @param n Unit plane normal.
 * @param extent Body box corners.
 * @param tol Positive distance tolerance.
 * @param out Receives up to two meridians.
 * @return Number of valid meridians or zero on a miss.
 */
unsigned Meridians(
    const FaceSurface&       s,
    glm::dvec3               o,
    glm::dvec3               n,
    const AxisExtent&        extent,
    double                   tol,
    std::array<Meridian, 2>& out) noexcept {
    using Kind          = FaceSurfaceKind;
    const auto contains = [&](glm::dvec3 p) { return std::abs(glm::dot(p - o, n)) <= tol; };
    const auto base     = s.origin_ - n * glm::dot(s.origin_ - o, n);
    if (!Finite(base)) {
        return 0;
    }
    if (s.kind_ == Kind::SPHERE) {
        glm::dvec3 x(0.), y;
        if (!contains(s.origin_) || !OrthogonalFrame(n, x, y)) {
            return 0;
        }
        out[0] = {base, x, glm::cross(n, x), s.radius_, false};
        return 1;
    }
    auto z = s.axis_;
    if (!Unitize(z)) {
        return 0;
    }
    const auto tilt = glm::dot(z, n);
    auto       x    = z - n * tilt;
    if (!Unitize(x)) {
        return 0;
    }
    if (s.kind_ == Kind::PLANE) {
        double reach = 0.;
        for (auto p : extent) {
            reach = std::max(reach, glm::length(p - o));
        }
        auto line = glm::cross(n, z);
        if (std::abs(tilt) * reach > tol || !Unitize(line)) {
            return 0;
        }
        const auto point = base + x * (glm::dot(s.origin_ - base, z) / glm::dot(x, z));
        if (!Finite(point)) {
            return 0;
        }
        out[0] = {point, line, {}, std::nullopt, false};
        return 1;
    }
    double lo = glm::dot(extent.front() - s.origin_, z), hi = lo;
    for (auto p : extent) {
        const auto h = glm::dot(p - s.origin_, z);
        lo           = std::min(lo, h);
        hi           = std::max(hi, h);
    }
    if (!contains(s.origin_ + z * lo) || !contains(s.origin_ + z * hi)) {
        return 0;
    }
    const auto y = glm::cross(n, x);
    for (unsigned i = 0; i < 2; ++i) {
        const auto sign = i ? -1. : 1.;
        if (s.kind_ == Kind::CONE) {
            out[i] = {
                base,
                x * std::cos(s.half_angle_) + y * (sign * std::sin(s.half_angle_)),
                {},
                std::nullopt,
                true};
        } else {
            out[i] = {base + y * (sign * s.radius_), x, y, std::nullopt, false};
            if (s.kind_ == Kind::TORUS) {
                out[i].radius_ = s.minor_;
            }
        }
        if (!Finite(out[i].origin_) || !Finite(out[i].x_)) {
            return 0;
        }
    }
    return 2;
}
}

/**
 * @brief Finds a shared axis using two independent meridian planes per candidate.
 * @param faces Ordered selections from one or several bodies.
 * @param tolerance Positive zone tolerance.
 * @return Matched axis, first incompatible selection or reason for uncertainty.
 */
AxisMatch CommonAxis(std::span<const AxisFace> faces, double tolerance) {
    if (!(tolerance > 0. && std::isfinite(tolerance))) {
        return {};
    }
    std::map<const Boundary*, Detail::AxisExtent>                  boxes;
    std::vector<std::pair<FaceSurface, const Detail::AxisExtent*>> items;
    items.reserve(faces.size());
    std::optional<std::size_t> unproved;
    for (std::size_t i = 0; i < faces.size(); ++i) {
        const auto& body = faces[i].first.get();
        const auto  f    = faces[i].second;
        if (!body || f >= body.Shell().faces_.size()) {
            return {AxisStatus::INVALID, {}, i};
        }
        auto [it, inserted] = boxes.try_emplace(&body.Shell());
        if (inserted) {
            const auto extent = Detail::AxisCorners(body);
            if (!extent) {
                return {AxisStatus::INVALID, {}, i};
            }
            it->second = *extent;
        }
        const auto support = AnalyticFace(body, f);
        if (!support) {
            if (!unproved) {
                unproved = i;
            }
            continue;
        }
        items.emplace_back(*support, &it->second);
    }
    if (unproved) {
        return {AxisStatus::UNPROVED, {}, unproved};
    }
    const auto                      tol = tolerance / std::numbers::sqrt2;
    std::optional<std::size_t>      first;
    std::array<Detail::Meridian, 2> scratch;
    for (std::size_t i = 0; i < items.size(); ++i) {
        const auto& s = items[i].first;
        if (s.kind_ == FaceSurfaceKind::PLANE || s.kind_ == FaceSurfaceKind::SPHERE) {
            continue;
        }
        auto       axis = s.axis_;
        glm::dvec3 normal(0.), other;
        if (!Detail::OrthogonalFrame(axis, normal, other) || !Detail::Unitize(normal) ||
            !Detail::Unitize(other)) {
            continue;
        }
        std::size_t j = 0;
        for (; j < items.size(); ++j) {
            const auto& [face, extent] = items[j];
            if (!Detail::Meridians(face, s.origin_, normal, *extent, tol, scratch) ||
                !Detail::Meridians(face, s.origin_, other, *extent, tol, scratch)) {
                break;
            }
        }
        if (j == items.size()) {
            return {
                AxisStatus::ABOUT, {s.origin_, axis},
                 i
            };
        }
        if (!first) {
            first = j;
        }
    }
    return {first ? AxisStatus::NOT_ABOUT : AxisStatus::UNDETERMINED, {}, first};
}

}
