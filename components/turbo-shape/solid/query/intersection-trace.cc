/**
 * @file intersection-trace.cc
 * @brief Converts corrected intersections to shared-parameter cubic spans.
 * @details Adapted from NVIDIA USD BRep SmSurfaceIntersector::FlushCurve. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "intersection-trace.h"

#include "solid/nurbs/homogeneous.h"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid {

/**
 * @brief Keeps matching breakpoints in space and on both surfaces.
 * @param samples Corrected stations in march order.
 * @param tolerance Maximum short-segment distance in model units.
 * @param tangent Initial contact classification.
 * @return A complete trace or no value when no usable edge exists.
 */
std::optional<IntersectionTrace> IntersectionTrace::Build(
    std::span<const IntersectionStation> samples,
    double                               tolerance,
    bool                                 tangent) {
    const auto n = samples.size();
    if (n < 2 || n > (Basis::MaxKnots() - 2) / 3 || !std::isfinite(tolerance) || tolerance < 0.) {
        return {};
    }

    bool separated = false;
    for (std::size_t i = 0; i < n; ++i) {
        const auto& p = samples[i];
        if (!std::isfinite(p.parameter_) || !Detail::Finite(p.point_) ||
            !Detail::Finite(p.tangent_) || !std::isfinite(p.deviation_) ||
            !std::isfinite(p.angle_) || p.deviation_ < 0. || p.angle_ < 0.) {
            return {};
        }
        for (unsigned j = 0; j < 2; ++j) {
            if (!std::isfinite(p.uv_[j].x) || !std::isfinite(p.uv_[j].y) ||
                !std::isfinite(p.velocity_[j].x) || !std::isfinite(p.velocity_[j].y)) {
                return {};
            }
        }
        if (i) {
            if (!(p.parameter_ > samples[i - 1].parameter_)) {
                return {};
            }
            if (!separated) {
                const auto delta = p.point_ - samples[i - 1].point_;
                separated        = std::abs(delta.x) > tolerance || std::abs(delta.y) > tolerance ||
                            std::abs(delta.z) > tolerance ||
                            glm::dot(delta, delta) > tolerance * tolerance;
            }
        }
    }
    if (!separated) {
        return {};
    }

    // Merge a short last span before updating the maximum deviation or angle.
    const auto& last  = samples.back();
    const bool  merge = n > 2 && (last.parameter_ - samples[n - 2].parameter_) /
                                        (samples[n - 2].parameter_ - samples[n - 3].parameter_) <
                                    .1;
    const auto          count = n - merge;
    std::vector<double> knots;
    knots.reserve(3 * count + 2);
    std::array<std::vector<glm::dvec4>, 3> poles;
    for (auto& row : poles) {
        row.reserve(3 * count - 2);
    }

    // SmVector2d guards division for extreme UV scales. SmVector3d does not.
    const auto uvOffset = [](glm::dvec2 delta) {
        return 3. < std::abs(delta.x) * 1.e-12 || 3. < std::abs(delta.y) * 1.e-12 ? delta
                                                                                  : delta / 3.;
    };
    const auto& first     = samples.front();
    double      deviation = first.deviation_, angle = first.angle_;
    knots.push_back(first.parameter_);
    poles[0].emplace_back(first.point_, 1.);
    for (unsigned j = 0; j < 2; ++j) {
        poles[j + 1].emplace_back(first.uv_[j], 0., 1.);
    }
    for (std::size_t i = 1; i < count; ++i) {
        const auto& a    = samples[i - 1];
        const auto& b    = i + 1 == count ? last : samples[i];
        const auto  step = b.parameter_ - a.parameter_;
        knots.insert(knots.end(), 3, a.parameter_);
        poles[0].emplace_back(a.point_ + (a.tangent_ * step) / 3., 1.);
        poles[0].emplace_back(b.point_ - (b.tangent_ * step) / 3., 1.);
        poles[0].emplace_back(b.point_, 1.);
        for (unsigned j = 0; j < 2; ++j) {
            auto& row = poles[j + 1];
            row.emplace_back(a.uv_[j] + uvOffset(a.velocity_[j] * step), 0., 1.);
            row.emplace_back(b.uv_[j] - uvOffset(b.velocity_[j] * step), 0., 1.);
            row.emplace_back(b.uv_[j], 0., 1.);
        }
        deviation = std::max(deviation, b.deviation_);
        angle     = std::max(angle, b.angle_);
    }
    knots.insert(knots.end(), 4, last.parameter_);
    auto basis = Basis::Adopt(3, std::move(knots));
    if (!basis) {
        return {};
    }
    auto edge  = Curve::Adopt(Basis(*basis), std::move(poles[0]));
    auto left  = Curve::Adopt(Basis(*basis), std::move(poles[1]));
    auto right = Curve::Adopt(std::move(*basis), std::move(poles[2]));
    if (!edge || !left || !right) {
        return {};
    }
    auto kind = tangent ? Kind::TANGENT : Kind::CROSSING;
    if (!tangent && count > 2 && angle < 5. * (std::numbers::pi / 180.)) {
        kind = Kind::NEAR_TANGENT;
    }
    return IntersectionTrace{
        std::move(*edge), {std::move(*left), std::move(*right)},
         kind, deviation
    };
}

}
