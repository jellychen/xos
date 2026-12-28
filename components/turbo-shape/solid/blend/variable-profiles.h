/**
 * @file variable-profiles.h
 * @brief Constructs the five cubic profiles of a regular planar fillet.
 * @details Adapted from SmFilletIntersector::FlushCurve. See solid/NOTICE.
 */

#ifndef TS_SOLID_BLEND_VARIABLE_PROFILES_H
#define TS_SOLID_BLEND_VARIABLE_PROFILES_H

#include "variable-balance.h"

namespace XOS::TS::Solid::Detail {

/**
 * @brief Synchronized centerline, chart curves and lifted contact rails.
 */
struct VariableProfiles {
    Curve                center_;
    std::array<Curve, 2> uv_, rails_;
};

/**
 * @brief Converts a balanced route to cubic Bezier spans sharing the same knots.
 * @param charts Final support extensions. Lifting always uses zero offset.
 * @param points Balanced stations in curve order.
 * @return All five profiles or no value on invalid input, evaluation failure or cancellation.
 */
[[nodiscard]] inline std::optional<VariableProfiles> MakeVariableProfiles(
    const std::array<PlanarSupport, 2>& charts,
    std::span<const VariableCursor>     points) {
#if defined(__clang__)
#pragma clang fp contract(off)
#endif
    if (points.size() < 2 || points.size() > (Basis::MaxKnots() - 2) / 3 ||
        WorkScope::Cancelled()) {
        return {};
    }
    std::vector<double> knots;
    knots.reserve(3 * points.size() + 2);
    knots.push_back(points.front().parameter_);
    for (const auto& point : points) {
        knots.insert(knots.end(), 3, point.parameter_);
    }
    knots.push_back(points.back().parameter_);
    auto basis = Basis::Adopt(3, std::move(knots));
    if (!basis) {
        return {};
    }
    std::array<std::vector<glm::dvec4>, 5> poles;
    for (auto& polygon : poles) {
        polygon.reserve(3 * points.size() - 2);
    }
    for (std::size_t i = 0; i < points.size(); ++i) {
        if (WorkScope::Cancelled()) {
            return {};
        }
        const auto&                    point = points[i];
        const auto&                    march = point.march_;
        std::array<VariableSupport, 2> lift;
        for (unsigned j = 0; j < 2; ++j) {
            const auto sample = charts[j].Evaluate(march.rails_[j].point_, 0., 1.);
            if (!sample) {
                return {};
            }
            lift[j] = *sample;
        }
        /* Scale the UV derivatives before lifting. Scaling the lifted vector instead
         * changes rounding on extended supports. */
        const auto append = [&](double span, double side) {
            poles[0].emplace_back(march.center_ + side * ((march.tangent_ * span) / 3.), 1.);
            for (unsigned j = 0; j < 2; ++j) {
                const auto& rail    = march.rails_[j];
                const auto& jet     = lift[j];
                const auto  rate    = rail.rate_ * span;
                const auto  tangent = jet.du_ * rate.x + jet.dv_ * rate.y;
                poles[1 + j].emplace_back(rail.point_ + side * (rate / 3.), 0., 1.);
                poles[3 + j].emplace_back(jet.point_ + side * (tangent / 3.), 1.);
            }
        };
        if (i > 0) {
            append(point.parameter_ - points[i - 1].parameter_, -1.);
        }
        poles[0].emplace_back(march.center_, 1.);
        for (unsigned j = 0; j < 2; ++j) {
            poles[1 + j].emplace_back(march.rails_[j].point_, 0., 1.);
            poles[3 + j].emplace_back(lift[j].point_, 1.);
        }
        if (i + 1 < points.size()) {
            append(points[i + 1].parameter_ - point.parameter_, 1.);
        }
    }
    const auto make = [&](unsigned i) {
        return Curve::Adopt(i == 4 ? std::move(*basis) : Basis(*basis), std::move(poles[i]));
    };
    auto center = make(0), u = make(1), v = make(2), a = make(3), b = make(4);
    if (!center || !u || !v || !a || !b) {
        return {};
    }
    return VariableProfiles{
        std::move(*center), {std::move(*u), std::move(*v)},
         {std::move(*a), std::move(*b)}
    };
}

}

#endif
