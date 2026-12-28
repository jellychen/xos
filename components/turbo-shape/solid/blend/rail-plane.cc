/**
 * @file rail-plane.cc
 * @brief Evaluates box trims and offset surfaces for the two-radius corner solver.
 * @details Adapted from NVIDIA USD BRep SmPlane, SmOffsetSurface and SmSurfPtSolveStepper. See
 * solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "rail-plane.h"

#include <cmath>

#include <glm/glm.hpp>

namespace XOS::TS::Solid::Detail {
namespace {

using Vec = glm::dvec3;
using UV  = glm::dvec2;

/**
 * @brief Applies the two successive normalizations in the chart reflection.
 * @param q Vec after exchanging the face axes.
 * @return UV in the mirrored basis.
 */
[[nodiscard]] UV Reflect(UV q) noexcept {
    const double x = 1. / std::sqrt(2.);
    const double z = x / std::sqrt(x * x + x * x);
    const double d = x * x - z * z, t = x * x + z * z;
    return {t * q.x + d * q.y, d * q.x + t * q.y};
}

/**
 * @brief Offsets a bilinear jet along its varying unit normal.
 * @param jet Surface data before the inward displacement.
 * @param radius Positive offset distance.
 * @return Whether a normal could be constructed.
 */
[[nodiscard]] bool Offset(SurfaceJet& jet, double radius) noexcept {
    const Vec    cross = glm::cross(jet.du_, jet.dv_);
    const double m     = glm::length(cross);
    if (!(m > 0.) || !std::isfinite(m)) {
        return false;
    }
    const Vec    n  = cross / m;
    const Vec    cu = glm::cross(jet.du_, jet.duv_), cv = glm::cross(jet.duv_, jet.dv_);
    const double mu = glm::dot(n, cu), mv = glm::dot(n, cv);
    const Vec    nu = (cu - mu * n) / m, nv = (cv - mv * n) / m;
    const double muu = (glm::dot(cu, cu) - mu * mu) / m;
    const double muv = (glm::dot(cu, cv) - mu * mv) / m;
    const double mvv = (glm::dot(cv, cv) - mv * mv) / m;

    jet.point_ -= radius * n;
    jet.du_ -= radius * nu;
    jet.dv_ -= radius * nv;
    jet.duu_ -= radius * ((-2. * mu * nu - muu * n) / m);
    jet.duv_ -= radius * ((-mu * nv - mv * nu - muv * n) / m);
    jet.dvv_ -= radius * ((-2. * mv * nv - mvv * n) / m);
    return true;
}

}

RailPlane::RailPlane(Vec size, Vec pick, int axis) noexcept
    : axis_(axis),
      u_(axis == 0 ? 1 : 0),
      v_(axis == 2 ? 1 : 2),
      swapped_((axis == 1) == (pick[axis] != 0.)),
      origin_(pick[axis]) {
    if (swapped_) {
        std::swap(u_, v_);
    }
    length_ = {size[u_], size[v_]};
    high_ = last_ = length_;
}

Vec RailPlane::Point(double x, double y) const noexcept {
    glm::dvec3 p{};
    p[axis_] = origin_;
    p[u_]    = x;
    p[v_]    = y;
    return p;
}

std::pair<UV, UV> RailPlane::Trim(int along, double fixed, double t) const noexcept {
    const bool   first  = along == u_;
    const double length = first ? length_.x : length_.y;
    if (!swapped_) {
        const double x = t / length * length, dx = (1. / length) * length;
        return {first ? UV(x, fixed) : UV(fixed, x), first ? UV(dx, 0) : UV(0, dx)};
    }
    const UV     a = Reflect(first ? UV(0, fixed) : UV(fixed, 0));
    const UV     b = Reflect(first ? UV(length, fixed) : UV(fixed, length));
    const double r = length - t, den = r + t;
    return {(r / den) * a + (t / den) * b, (-1. / den) * a + (1. / den) * b};
}

bool RailPlane::Extend(int axis, double value) noexcept {
    if (value >= low_[axis] && value <= high_[axis]) {
        return true;
    }
    const bool   below  = value < low_[axis];
    const double width  = high_[axis] - low_[axis];
    const double target = below ? value - width : value + width;
    if (!std::isfinite(target)) {
        return false;
    }

    double& knot = below ? low_[axis] : high_[axis];
    double& pole = below ? first_[axis] : last_[axis];
    while (knot != target) {
        const double span = high_[axis] - low_[axis], dist = target - knot;
        const double next = std::abs(dist) <= .9 * span ? target : knot + (below ? -.9 : .9) * span;
        if (next == knot || !std::isfinite(next)) {
            return false;
        }
        pole += ((next - knot) / span) * (last_[axis] - first_[axis]);
        knot = next;
    }
    return std::isfinite(pole);
}

std::optional<SurfaceJet> RailPlane::Evaluate(UV q, double radius) noexcept {
    SurfaceJet jet{};
    if (q.x >= 0. && q.x <= length_.x && q.y >= 0. && q.y <= length_.y) {
        jet.point_ = Point(q.x, q.y);
        jet.point_[axis_] += origin_ != 0. ? -radius : radius;
        jet.du_[u_] = 1.;
        jet.dv_[v_] = 1.;
        return jet;
    }
    if (!Extend(0, q.x) || !Extend(1, q.y)) {
        return {};
    }
    const double left = q.x - low_.x, right = high_.x - q.x;
    const double bottom = q.y - low_.y, top = high_.y - q.y;

    /* Contact positions use V then U. Offset derivatives accumulate one tensor term at a time. */
    if (radius == 0.) {
        for (int i = 0; i < 2; ++i) {
            const double     x   = i ? last_.x : first_.x;
            const glm::dvec3 col = (top / (bottom + top)) * Point(x, first_.y) +
                                   (bottom / (bottom + top)) * Point(x, last_.y);
            jet.point_ += ((i ? left : right) / (left + right)) * col;
        }
        return jet;
    }
    const double du = 1. / (left + right), dv = 1. / (bottom + top);
    for (int i = 0; i < 2; ++i) {
        const double x = i ? last_.x : first_.x, wu = (i ? left : right) * du, uu = i ? du : -du;
        for (int j = 0; j < 2; ++j) {
            const glm::dvec3 p  = Point(x, j ? last_.y : first_.y);
            const double     wv = (j ? bottom : top) * dv, vv = j ? dv : -dv;
            jet.point_ += (wu * wv) * p;
            jet.du_ += (uu * wv) * p;
            jet.dv_ += (wu * vv) * p;
            jet.duv_ += (uu * vv) * p;
        }
    }
    if (!Offset(jet, radius)) {
        return {};
    }
    return jet;
}

std::optional<UV> RailPlane::Project(glm::dvec3 point, UV q, double radius) noexcept {
    const auto jet = Evaluate(q, radius);
    if (!jet) {
        return {};
    }
    const auto   gap = jet->point_ - point;
    const double mu = glm::length(jet->du_), mv = glm::length(jet->dv_);
    const auto   u = jet->du_ / mu, v = jet->dv_ / mv;
    const auto   der = [](glm::dvec3 n, glm::dvec3 h, double scale) {
        return (h - glm::dot(n, h) * n) / scale;
    };
    const double f = glm::dot(gap, u), s = glm::dot(gap, v);
    const double fu  = glm::dot(jet->du_, u) + glm::dot(gap, der(u, jet->duu_, mu));
    const double fv  = glm::dot(jet->dv_, u) + glm::dot(gap, der(u, jet->duv_, mu));
    const double su  = glm::dot(jet->du_, v) + glm::dot(gap, der(v, jet->duv_, mv));
    const double sv  = glm::dot(jet->dv_, v) + glm::dot(gap, der(v, jet->dvv_, mv));
    const double det = fu * sv - su * fv;
    if (det == 0. || !std::isfinite(det)) {
        return {};
    }

    /* Preserve AdjustStep's rebase even when the step remains in the search domain. */
    UV out            = q + UV(-(f * sv - s * fv) / det, -(fu * s - su * f) / det);
    out               = q + (out - q);
    const auto result = Evaluate(out, radius);
    if (!result) {
        return {};
    }
    return glm::length(result->point_ - point) < 2. * radius ? out : q;
}

}
