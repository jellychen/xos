/**
 * @file drop-span.cc
 * @brief Assembles projected Hermite pieces and aligns their boundary tangents.
 * @details Adapted from NVIDIA USD BRep SmSurfaceDropLib.cpp. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "drop-span.h"

#include <algorithm>
#include <cmath>
#include <glm/common.hpp>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid::Detail {

/**
 * @brief Builds a cubic spline without merging the terminal projection span.
 * @param spans Continuous regular intervals in ascending parameter order.
 * @param low Minimum allowed UV coordinates.
 * @param high Maximum allowed UV coordinates.
 * @param tolerance Proximity thresholds for constraining boundary handles.
 * @return One checked UV curve or no value when the run must be split or rejected.
 */
std::optional<Curve> DropSpan::Join(
    std::span<const DropSpan> spans,
    glm::dvec2                low,
    glm::dvec2                high,
    glm::dvec2                tolerance) {
    constexpr double      kZero     = 1.e-12;
    constexpr std::size_t kMaxSpans = (10000 - 2) / 3;
    if (spans.empty() || spans.size() > kMaxSpans) {
        return {};
    }
    for (int axis = 0; axis < 2; ++axis) {
        if (!(std::isfinite(low[axis]) && std::isfinite(high[axis]) && high[axis] > low[axis] &&
              std::isfinite(tolerance[axis]) && tolerance[axis] >= 0.)) {
            return {};
        }
    }

    std::vector<double>     knots;
    std::vector<glm::dvec4> poles;
    knots.reserve(3 * spans.size() + 5);
    poles.reserve(3 * spans.size() + 1);
    for (const auto& [a, b] : spans) {
        const auto dt = b.parameter_ - a.parameter_;
        for (const auto* p : {&a, &b}) {
            if (!(std::isfinite(p->point_.x) && std::isfinite(p->point_.y) &&
                  std::isfinite(p->derivative_.x) && std::isfinite(p->derivative_.y))) {
                return {};
            }
        }
        if (!std::isfinite(dt) || dt < 0.) {
            return {};
        }
        if (dt < kZero) {
            if (!poles.empty()) {
                return {};
            }
            continue;
        }
        if (poles.empty()) {
            knots.insert(knots.end(), 4, a.parameter_);
            poles.emplace_back(glm::clamp(a.point_, low, high), 0., 1.);
        } else if (
            std::abs(knots.back() - a.parameter_) > kZero ||
            !(glm::distance(glm::dvec2(poles.back()), a.point_) <= kZero)) {
            return {};
        }

        // Only knot positions are clamped. Interior handles may leave the domain.
        poles.emplace_back(a.point_ + a.derivative_ * dt / 3., 0., 1.);
        poles.emplace_back(b.point_ - b.derivative_ * dt / 3., 0., 1.);
        poles.emplace_back(glm::clamp(b.point_, low, high), 0., 1.);
        knots.insert(knots.end(), 3, b.parameter_);
    }
    if (poles.empty()) {
        return {};
    }
    knots.push_back(knots.back());
    for (std::size_t i = 0; i < poles.size(); i += 3) {
        for (int axis = 0; axis < 2; ++axis) {
            const auto position = poles[i][axis];
            if (position >= low[axis] + tolerance[axis] &&
                position <= high[axis] - tolerance[axis]) {
                continue;
            }
            if (i && i + 1 < poles.size()) {
                poles[i - 1][axis] = position;
                poles[i + 1][axis] = position;
            } else {
                auto& handle = poles[i ? i - 1 : i + 1][axis];
                handle       = std::clamp(handle, low[axis], high[axis]);
            }
        }
    }
    auto basis = Basis::Adopt(3, std::move(knots));
    return basis ? Curve::Adopt(std::move(*basis), std::move(poles)) : std::nullopt;
}

}
