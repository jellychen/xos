/**
 * @file planar-projection.cc
 * @brief Reads spatial intervals as projected primitives or exact control nets.
 * @details C++20 adaptation of SolidCore projection. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "planar-projection.h"

#include "projection-net.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid {

namespace {

constexpr std::size_t kEdgeWork = 262144;

/**
 * @brief Debits only work that fits the requested allowance.
 * @param budget Remaining visits.
 * @param amount Requested visits.
 * @return True after successful subtraction.
 */
bool Charge(std::size_t& budget, std::size_t amount) noexcept {
    if (budget < amount) {
        return false;
    }
    budget -= amount;
    return true;
}

/**
 * @brief Checks endpoints and charges the bounded analytic pass in reference order.
 * @param curve Spatial control net.
 * @param range Increasing interval.
 * @param forward Traversal sense.
 * @param ends Expected start and finish.
 * @param plane Destination frame.
 * @param tolerance Endpoint and shape tolerance.
 * @param work Remaining local allowance.
 * @return Analytic piece or no value if a spline is required.
 */
std::optional<PlanarPiece> Analytic(
    const Curve&       curve,
    glm::dvec2         range,
    bool               forward,
    const SpatialLine& ends,
    const PlaneForm&   plane,
    double             tolerance,
    std::size_t&       work) {
    if (!Charge(work, 1) || !(range.x < range.y)) {
        return {};
    }
    const auto a = curve.Point(forward ? range.x : range.y),
               b = curve.Point(forward ? range.y : range.x);
    if (!a || !b || glm::distance(*a, ends[0]) > tolerance ||
        glm::distance(*b, ends[1]) > tolerance) {
        return {};
    }
    const auto n     = curve.Controls().size();
    const auto width = curve.Space().Degree() + 1;
    if (n > 131072 || !Charge(work, n * curve.Space().Knots().size() * width) || n > 4096 ||
        !Charge(work, 2 * n * width)) {
        return {};
    }
    return Detail::ReadPrimitive(curve, range, forward, {*a, *b}, plane, tolerance, work);
}

/**
 * @brief Projects a homogeneous interval, normalizing by its largest weight.
 * @param net Clamped native interval.
 * @param forward Traversal sense.
 * @param ends Expected ordered endpoints.
 * @param plane Target frame.
 * @param tolerance Absolute endpoint allowance.
 * @return Exact local spline or no value if the precision requirements fail.
 */
std::optional<ProjectedSpline> FlattenNet(
    CurveData          net,
    bool               forward,
    const SpatialLine& ends,
    const PlaneForm&   plane,
    double             tolerance) {
    auto& poles = net.controls_;
    if (poles.size() > 131072) {
        return {};
    }
    if (!forward) {
        std::ranges::reverse(poles);
        std::ranges::reverse(net.knots_);
        for (double& t : net.knots_) {
            t = -t;
        }
    }
    double largest = 0.;
    for (auto p : poles) {
        largest = std::max(largest, p.w);
    }

    ProjectedSpline result;
    result.degree_ = net.degree_;
    result.knots_  = std::move(net.knots_);
    result.points_.reserve(poles.size());
    const double origin = glm::length(plane.origin_);
    for (auto p : poles) {
        p /= largest;
        if (!(p.w >= 1.e-12)) {
            return {};
        }
        const auto v = glm::dvec3(p) / p.w;
        const auto i = result.points_.size();
        if ((i == 0 && glm::distance(v, ends[0]) > tolerance) ||
            (i + 1 == poles.size() && glm::distance(v, ends[1]) > tolerance)) {
            return {};
        }
        const double magnitude = std::abs(v.x) + std::abs(v.y) + std::abs(v.z) + origin;
        if (magnitude * std::numeric_limits<double>::epsilon() * 256. > tolerance * .1) {
            return {};
        }
        const auto       delta = v - plane.origin_;
        const glm::dvec2 local{glm::dot(delta, plane.du_), glm::dot(delta, plane.dv_)};
        if (!std::isfinite(local.x) || !std::isfinite(local.y)) {
            return {};
        }
        result.points_.push_back(local);

        /*
         * A polynomial net has no explicit weights. Allocate the array only
         * when the first nonunit normalized weight establishes rationality.
         */
        if (p.w != 1. && result.weights_.empty()) {
            result.weights_.reserve(poles.size());
            result.weights_.resize(i, 1.);
        }
        if (p.w != 1. || !result.weights_.empty()) {
            result.weights_.push_back(p.w);
        }
    }
    return result;
}

}

/**
 * @brief Projects a spatial spline interval with endpoint verification.
 * @param curve Positive-weight spatial spline.
 * @param interval Increasing native parameter bounds.
 * @param forward Traverse increasing parameters if true.
 * @param ends Expected spatial endpoints in traversal order.
 * @param plane Target orthonormal frame.
 * @param tolerance Absolute tolerance in model units.
 * @param work Local work units remaining after projection.
 * @return Owned planar spans or no result for exhausted work or unresolved geometry.
 */
std::optional<std::vector<PlanarPiece>> ProjectCurve(
    const Curve&       curve,
    glm::dvec2         interval,
    bool               forward,
    const SpatialLine& ends,
    const PlaneForm&   plane,
    double             tolerance,
    std::size_t&       work) {
    std::size_t nets = 0;
    return ProjectCurveWithin(curve, interval, forward, ends, plane, tolerance, work, nets);
}

/**
 * @brief Projects a spatial spline interval with endpoint verification.
 * @param curve Positive-weight spatial spline.
 * @param interval Increasing native parameter bounds.
 * @param forward Traverse increasing parameters if true.
 * @param ends Expected spatial endpoints in traversal order.
 * @param plane Target orthonormal frame.
 * @param tolerance Absolute tolerance in model units.
 * @param work Local work units remaining after projection.
 * @param nets Shared control visits remaining after debiting the operation.
 * @return Owned planar spans or no result for exhausted work or unresolved geometry.
 */
std::optional<std::vector<PlanarPiece>> ProjectCurveWithin(
    const Curve&       curve,
    glm::dvec2         interval,
    bool               forward,
    const SpatialLine& ends,
    const PlaneForm&   plane,
    double             tolerance,
    std::size_t&       work,
    std::size_t&       nets) {
    const auto finite = [](glm::dvec3 v) {
        return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
    };
    if (!(interval.x <= interval.y && tolerance > 0. && std::isfinite(tolerance)) ||
        !finite(ends[0]) || !finite(ends[1]) || !finite(plane.origin_) || !finite(plane.du_) ||
        !finite(plane.dv_)) {
        return {};
    }
    const auto allowance = work / 2;
    auto       remaining = allowance;
    auto       primitive = Analytic(curve, interval, forward, ends, plane, tolerance, remaining);
    work -= allowance - remaining;
    std::vector<PlanarPiece> output;
    if (primitive) {
        output.push_back(std::move(*primitive));
        return output;
    }

    const auto n      = curve.Controls().size();
    const auto degree = curve.Space().Degree();
    if (n > 131072 || !Charge(IsBigNet(curve) ? nets : work, 2 * n * (degree + 1))) {
        return {};
    }
    auto data = Detail::ClipProjection(degree, curve.Space().Knots(), curve.Controls(), interval);
    if (!data) {
        return {};
    }
    auto spline = FlattenNet(std::move(*data), forward, ends, plane, tolerance);
    if (!spline) {
        return {};
    }
    output.emplace_back(std::move(*spline));
    return output;
}

/**
 * @brief Projects and classifies an increasing interval with the standard local budget.
 * @param curve Positive-weight spatial spline.
 * @param interval Increasing native parameter bounds.
 * @param ends Expected spatial endpoints in traversal order.
 * @param plane Target orthonormal frame.
 * @param tolerance Absolute tolerance in model units.
 * @param limit Maximum controls per output spline.
 * @param maxCoord Exclusive sketch coordinate limit.
 * @return Images, empty for unresolved geometry or no value on refusal.
 */
std::optional<std::vector<SketchProjection>> ProjectedPart(
    const Curve&       curve,
    glm::dvec2         interval,
    const SpatialLine& ends,
    const PlaneForm&   plane,
    double             tolerance,
    std::size_t        limit,
    double             maxCoord) {
    auto       work   = kEdgeWork;
    const auto pieces = ProjectCurve(curve, interval, true, ends, plane, tolerance, work);
    if (!pieces) {
        return std::vector<SketchProjection>{};
    }
    return ClassifyPieces(plane, *pieces, limit, maxCoord);
}

}
