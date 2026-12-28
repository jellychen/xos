/**
 * @file drop-step.cc
 * @brief Predicts and minimizes one projected endpoint.
 * @details Adapted from SmDropPt::GetNextPoint and smgu_VecLinCombTwoVectors. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "drop-step.h"

#include "solid/nurbs/homogeneous.h"

#include <algorithm>
#include <cmath>
#include <glm/common.hpp>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid::Detail {

/**
 * @brief Keeps the first-order prediction when the acceleration system is singular.
 * @param patch Borrowed support evaluator.
 * @param start UV position and first derivative.
 * @param surface One-sided support derivatives.
 * @param acceleration Spatial second derivative.
 * @param parameter Trial parameter.
 * @param target Trial spatial position.
 * @param low Lower domain corner.
 * @param high Upper domain corner.
 * @return Seed and local solution before boundary classification, or no value on failure.
 */
std::optional<DropStep> DropStep::Solve(
    TensorEvaluator&  patch,
    const DropJet&    start,
    const SurfaceJet& surface,
    glm::dvec3        acceleration,
    double            parameter,
    glm::dvec3        target,
    glm::dvec2        low,
    glm::dvec2        high) noexcept {
    const auto& [u, v] = patch.Net().basis_;
    const auto dt      = parameter - start.parameter_;
    if (!std::isfinite(dt) || !Finite(acceleration) || !Finite(target)) {
        return {};
    }
    const auto size    = high - low;
    const auto epsilon = std::max(1.e-12 * (1. + size.x), 1.e-12 * (1. + size.y));
    for (int axis = 0; axis < 2; ++axis) {
        const auto range = patch.Net().basis_[axis].Range();
        if (!(range.x <= low[axis] && low[axis] < high[axis] && high[axis] <= range.y &&
              start.point_[axis] + epsilon >= low[axis] &&
              start.point_[axis] - epsilon <= high[axis])) {
            return {};
        }
    }

    const auto x = start.derivative_.x, y = start.derivative_.y;
    const auto curvature = surface.duu_ * x * x + 2. * surface.duv_ * x * y + surface.dvv_ * y * y;
    const auto rhs       = acceleration - curvature;
    const auto a = glm::dot(surface.du_, surface.du_), b = glm::dot(surface.du_, surface.dv_);
    const auto c = glm::dot(surface.dv_, surface.dv_), det = a * c - b * b;
    const auto d = glm::dot(surface.du_, rhs), e = glm::dot(surface.dv_, rhs);
    const glm::dvec2 numerator{d * c - e * b, a * e - b * d};
    if (!std::isfinite(det) || !Finite(glm::dvec3(numerator, 0.))) {
        return {};
    }
    glm::dvec2 second(0.);
    if (det != 0. && std::abs(det) >= std::abs(numerator.x) * 1.e-12 &&
        std::abs(det) >= std::abs(numerator.y) * 1.e-12) {
        second = numerator / det;
    }

    auto seed = start.point_ + dt * start.derivative_;
    seed += second * (dt * dt / 2.);
    if (!Finite(glm::dvec3(seed, 0.))) {
        return {};
    }
    const auto delta = glm::abs(seed - start.point_);
    if (delta.x > 1.5 * size.x || delta.y > 1.5 * size.y) {
        seed = start.point_;
    }
    seed = glm::clamp(seed, low, high);
    const auto hit =
        MinimizePoint(patch, target, seed, low, high, u.Count() == 2 && v.Count() == 2);
    if (!hit) {
        return {};
    }
    return DropStep{seed, *hit};
}

}
