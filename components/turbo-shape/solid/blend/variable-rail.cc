/**
 * @file variable-rail.cc
 * @brief Selects an end beyond the first vertex when a rail crosses its own seam.
 * @details Adapted from SmFilletGeom::TrimRailCurves and SmBSplineCurve::Trim. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "variable-rail.h"

#include "variable-order.h"
#include "solid/curve/spline-projection.h"
#include "solid/runtime/work-scope.h"

#include <algorithm>
#include <cmath>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid::Detail {
namespace {

/**
 * @brief Snaps in increasing knot order, restoring the interval if it would collapse.
 * @param space Original rail knots.
 * @param interval Projected parameters.
 * @return Active part of the natural domain.
 */
glm::dvec2 SnapRail(const Basis& space,glm::dvec2 interval) {
    const auto domain=space.Range();
    if(domain.x>=interval.x-1.e-12 && domain.y<=interval.y+1.e-12) {
        return domain;
    }
    const auto tol=100.*(1.e-12*(1.+glm::abs(interval)));
    auto result=interval;
    for(double t:space.Knots()) {
        if(std::abs(t-result.x)<tol.x) {
            result.x=t;
        }
        if(std::abs(t-result.y)<tol.y) {
            result.y=t;
            break;
        }
        if(t>result.y+tol.y) {
            break;
        }
    }
    return std::abs(result.x-result.y)<tol.x+tol.y?interval:result;
}

}

std::optional<RailSegment> TrimVariableRail(const Curve& rail,glm::dvec3 start,glm::dvec3 end,
    double tolerance,std::vector<XOS::TS::Solid::CurvePoint>* solutions) {
    if(solutions) {
        solutions->clear();
    }
    if(!(tolerance>0.) || !std::isfinite(tolerance) || !(glm::distance(start,end)>tolerance) ||
        rail.Space().Degree()!=3 || !rail.Space().IsClamped() || WorkScope::Cancelled() ||
        std::ranges::any_of(rail.Controls(),[](const auto& p){return p.w!=1.;})) {
        return {};
    }
    CurveProjection first{};
    double limit=tolerance;
    for(double scale=10.;scale<100.;scale+=10.) {
        first=ProjectPolynomialPoint(rail,start,limit);
        if(first.point_ || WorkScope::Cancelled()) {
            break;
        }
        limit=scale*tolerance;
    }
    if(!first.point_ || WorkScope::Cancelled()) {
        return {};
    }
    std::vector<XOS::TS::Solid::CurvePoint> local;
    auto& ends=solutions?*solutions:local;
    if(!ProjectPolynomialPoint(rail,end,tolerance,&ends).completed_ || ends.empty()) {
        return {};
    }
    const auto a=CleanVariableCoordinate(first.point_->parameter_);
    auto best=ends.begin();
    for(auto i=best+1;i!=ends.end();++i) {
        if(i->parameter_>a && i->distance_<=best->distance_) {
            best=i;
        }
    }
    if(!(a<best->parameter_) || WorkScope::Cancelled()) {
        return {};
    }
    const glm::dvec2 projected(a,best->parameter_);
    const auto range=SnapRail(rail.Space(),projected);
    auto piece=rail.Segment(range.x,range.y);
    if(!piece) {
        return {};
    }
    return RailSegment{projected,std::move(*piece)};
}

}
