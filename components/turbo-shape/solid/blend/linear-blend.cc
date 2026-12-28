/**
 * @file linear-blend.cc
 * @brief Builds both Hermite rails directly in a single homogeneous control net.
 * @details Adapted from NVIDIA SMLib FlushCurve and SmLinearCrossSectionFSG. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "linear-blend.h"

#include <cmath>
#include <utility>
#include <vector>

namespace XOS::TS::Solid {
namespace {

/**
 * @brief Scales in parameter space before applying the two surface partials.
 * @param sample Unoffset support contact.
 * @param width Length of the current trace span.
 * @return Displacement from an endpoint to the adjacent cubic handle in forward order.
 */
glm::dvec3 Handle(const RailContact& sample, double width) noexcept {
    const auto delta = sample.velocity_ * width;
    return (sample.du_ * delta.x + sample.dv_ * delta.y) / 3.;
}

}

/**
 * @brief Shares every interior endpoint and preserves the two independent one-sided handles.
 * @param stations Synchronized trace samples, including both endpoints of a closed trace.
 * @return Tensor sheet with the original trace knots or an invalid surface.
 */
Surface LinearBlendSurface(std::span<const RailStation> stations) {
    /*
     * A cubic with n stations uses 3n+2 full knots. Bound the allocation by the Basis limit.
     */
    if (stations.size() < 2 || stations.size() > (Basis::MaxKnots() - 2) / 3) {
        return {};
    }

    std::vector<double> knots;
    knots.reserve(3 * stations.size() + 2);
    knots.push_back(stations.front().parameter_);
    for (const auto& station : stations) {
        if (!std::isfinite(station.parameter_) ||
            (knots.size() > 1 && station.parameter_ <= knots.back()) ||
            station.sides_[0].point_ == station.sides_[1].point_) {
            return {};
        }
        knots.insert(knots.end(), 3, station.parameter_);
    }
    knots.push_back(stations.back().parameter_);
    auto along = Basis::Adopt(3, std::move(knots));
    if (!along) {
        return {};
    }

    Tensor net{
        {std::move(*along), *Basis::Uniform(1)},
        {}
    };
    net.controls_.reserve(2 * net.basis_[0].Count());
    for (std::size_t side = 0; side < 2; ++side) {
        net.controls_.emplace_back(stations.front().sides_[side].point_, 1.);
        for (std::size_t i = 1; i < stations.size(); ++i) {
            const double width = stations[i].parameter_ - stations[i - 1].parameter_;
            const auto&  a     = stations[i - 1].sides_[side];
            const auto&  b     = stations[i].sides_[side];
            net.controls_.emplace_back(a.point_ + Handle(a, width), 1.);
            net.controls_.emplace_back(b.point_ - Handle(b, width), 1.);
            net.controls_.emplace_back(b.point_, 1.);
        }
    }
    return Surface::Nurbs(std::move(net));
}

}
