/**
 * @file drop-pole.cc
 * @brief Matches the nonvanishing tangent of a collapsed side to a spatial edge.
 * @details Adapted from SmSurface::FindDegenParamForDirection and SmLocalSolve1d. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "drop-pole.h"

#include <algorithm>
#include <cmath>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid::Detail {
namespace {
using Point = glm::dvec3;
using UV    = glm::dvec2;

/**
 * @brief Solves the stationary condition on the unitized transverse tangent.
 * @param patch Surface derivative cache.
 * @param uv Natural boundary and initial free coordinate.
 * @param fixed Fixed parameter axis.
 * @param direction Signed unit target.
 * @return The bounded Newton solution on convergence.
 */
std::optional<UV> Refine(TensorEvaluator& patch, UV uv, int fixed, Point direction) noexcept {
    const auto range = patch.Net().basis_[1 - fixed].Range();
    const auto limit = (range.y - range.x) * .08 + 1.e-12;
    auto&      value = uv[1 - fixed];
    for (unsigned iteration = 0; iteration < 100; ++iteration) {
        SurfacePartials p{};
        if (!patch.Partials(uv, p)) {
            return {};
        }
        const auto& tangent = fixed ? p[0][1] : p[1][0];
        const auto& first   = p[1][1];
        const auto& second  = fixed ? p[2][1] : p[1][2];
        const auto  length  = glm::length(tangent);
        if (!(length >= 1.e-12)) {
            return {};
        }
        const auto unit       = tangent / length;
        const auto speed      = glm::dot(unit, first);
        const auto derivative = (first - speed * unit) / length;
        const auto residual   = glm::dot(derivative, direction);
        if (std::abs(residual) < 1.e-12) {
            return uv;
        }
        const auto acceleration = glm::dot(derivative, first) + glm::dot(unit, second);
        auto       slope =
            glm::dot((second - 2. * speed * derivative - acceleration * unit) / length, direction);
        if (std::abs(slope) <= 1.e-12) {
            slope = slope < 0. ? -1. : 1.;
        }
        auto step = -residual / slope;
        if (std::abs(step) > limit) {
            step = std::copysign(.99 * limit, step);
        }
        const double next = std::clamp(value + step, range.x, range.y);
        if (next == value && std::abs(residual) < .0001) {
            return uv;
        }
        if (next == value) {
            return {};
        }
        value = next;
    }
    return {};
}

}

/**
 * @brief Requires equality of the complete row, not just its endpoints.
 * @param net Tensor with validated dimensions.
 * @param axis Fixed coordinate.
 * @param parameter Natural endpoint.
 * @return True only when the whole side collapses in space.
 */
bool DropPole::Collapsed(const Tensor& net, int axis, double parameter) noexcept {
    if (axis != 0 && axis != 1) {
        return false;
    }
    const auto& basis = net.basis_[axis];
    const auto  range = basis.Range();
    if ((parameter != range.x && parameter != range.y) || !basis.IsClamped()) {
        return false;
    }
    const auto w = net.basis_[0].Count(), h = net.basis_[1].Count();
    if (net.controls_.size() != w * h) {
        return false;
    }
    const auto  first  = parameter == range.x ? 0 : (axis ? (h - 1) * w : w - 1);
    const auto  stride = axis ? 1 : w;
    const auto& p      = net.controls_[first];
    if (p.w != 1.) {
        return false;
    }
    for (std::size_t i = 1; i < (axis ? w : h); ++i) {
        if (net.controls_[first + i * stride] != p) {
            return false;
        }
    }
    return true;
}

/**
 * @brief Tests ten inset directions before solving from the near-best and best parameters.
 * @param patch Polynomial support.
 * @param uv Initial UV.
 * @param tangent Spatial tangent pointing away from the pole.
 * @return Chosen chart point or no value on singular or unresolved data.
 */
std::optional<UV> DropPole::Start(TensorEvaluator& patch, UV uv, Point tangent) noexcept {
    const auto& net = patch.Net();
    const bool  u = Collapsed(net, 0, uv.x), v = Collapsed(net, 1, uv.y);
    if (!u && !v) {
        return uv;
    }
    const auto length = glm::length(tangent);
    if ((u && v) || !(length >= 1.e-12)) {
        return {};
    }
    const int    fixed = v ? 1 : 0;
    const auto   range = net.basis_[1 - fixed].Range();
    const double width = range.y - range.x;
    const auto   left = range.x + .025 * width, right = range.y - .025 * width;
    Point        direction = tangent / length;
    if (uv[fixed] == net.basis_[fixed].Range().y) {
        direction = -direction;
    }
    double     best = -1., near = -1., guess = .5, closest = .5;
    const auto initial = uv[1 - fixed];
    for (int i = 0; i < 10; ++i) {
        const auto t   = double(i) / 9.;
        uv[1 - fixed]  = left + t * (right - left);
        const auto jet = patch.Evaluate(uv.x, uv.y, false);
        if (!jet) {
            return {};
        }
        const auto& axis  = fixed ? jet->dv_ : jet->du_;
        const auto  scale = glm::length(axis);
        if (!(scale >= 1.e-12)) {
            return {};
        }
        const auto value = glm::dot(axis / scale, direction);
        if (value > best) {
            best  = value;
            guess = t;
        }
        if (value > near - .04 &&
            (value > near + .04 || std::abs(t - initial) < std::abs(closest - initial))) {
            near    = value;
            closest = t;
        }
    }
    if (best < 0.) {
        return {};
    }
    uv[1 - fixed] = range.x + closest * width;
    if (auto result = Refine(patch, uv, fixed, direction)) {
        return result;
    }
    uv[1 - fixed] = range.x + guess * width;
    return Refine(patch, uv, fixed, direction);
}

}
