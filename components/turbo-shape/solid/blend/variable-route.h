/**
 * @file variable-route.h
 * @brief Joins both directions of an open planar intersection before fillet fitting.
 * @details Adapted from SmSurfaceIntersector::DoPointIntersection. See solid/NOTICE.
 */

#ifndef TS_SOLID_BLEND_VARIABLE_ROUTE_H
#define TS_SOLID_BLEND_VARIABLE_ROUTE_H

#include "variable-walk.h"

#include <algorithm>
#include <vector>

namespace XOS::TS::Solid::Detail {

/**
 * @brief Reverses the spatial and chart derivatives and accumulates spans in reverse order.
 * @param points Ordered station buffer. Positions and spine coordinates stay attached.
 */
inline void ReverseVariableRoute(std::span<VariableCursor> points) noexcept {
    std::ranges::reverse(points);
    double parameter = 0.;
    for (std::size_t i = 0; i < points.size(); ++i) {
        auto& cursor           = points[i];
        cursor.march_.tangent_ = -cursor.march_.tangent_;
        for (auto& rail : cursor.march_.rails_) {
            rail.rate_ = -rail.rate_;
        }
        const double delta =
            i + 1 < points.size() ? cursor.parameter_ - points[i + 1].parameter_ : 0.;
        cursor.parameter_ = parameter;
        parameter += delta;
    }
}

/**
 * @brief Traces a regular open intersection including its prescribed starting station.
 * @details Both directions use the same extended geometry and active offset. A failed
 * continuation invalidates the entire candidate, including the first direction.
 * @param chain Scratch geometry, discarded on failure.
 * @param search Oriented initial station after boundary direction selection.
 * @param path Ordered event constraints.
 * @param extendBefore Whether to trace beyond the starting station.
 * @param points Reusable output buffer, cleared on numerical failure or cancellation.
 * @return Final trace status. A single station cannot define an interpolant.
 */
[[nodiscard]] inline VariableFinish TraceVariableRoute(
    VariableIntersection&        chain,
    VariableStride               search,
    VariablePath                 path,
    bool                         extendBefore,
    std::vector<VariableCursor>& points) {
    points.clear();
    if (search.current_.parameter_ != 0. || !path.atFirst_ || std::abs(search.direction_) != 1.) {
        return VariableFinish::FAILED;
    }
    points.push_back(search.current_);
    const auto trace = [&] {
        search.current_.march_.step_ = 0.;
        const auto finish            = ContinueVariablePath(
            chain, search, path, [&](const VariableCursor& point) { points.push_back(point); });
        if (finish != VariableFinish::END && finish != VariableFinish::BOUNDARY &&
            finish != VariableFinish::EXTENSION && finish != VariableFinish::EXHAUSTED) {
            points.clear();
        }
        return finish;
    };
    const auto forward = trace();
    if (!extendBefore || points.empty()) {
        return forward;
    }
    ReverseVariableRoute(points);
    search = {
        points.back(), -search.direction_, search.angleLimit_, search.tolerance_, search.through_};
    if (chain.radius_) {
        search.current_.march_.offset_ = *chain.radius_ * chain.signs_[0];
    }
    path.atFirst_       = points.size() == 1;
    const auto backward = trace();
    ReverseVariableRoute(points);
    return backward;
}

}

#endif
