/**
 * @file variable-loop.cc
 * @brief Projects a shared spatial vertex before correcting regular UV end controls.
 * @details Adapted from SmFace::CreateUVTrimCurves, sm_FixUVTrimCurves and
 * SmVertexuse::ComputeUVPoint. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "variable-loop.h"

#include "solid/curve/closest.h"
#include "solid/query/drop-pole.h"
#include "solid/query/face-quadrature.h"
#include "solid/query/point-solve.h"

#include <algorithm>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid::Detail {
namespace {

using UV    = glm::dvec2;
using Point = glm::dvec3;

/**
 * @brief Edits a clamped polynomial endpoint only when the native local solve
 * retains the existing parameter. A genuine retrim needs a separate branch.
 * @param curve Existing UV projection.
 * @param start True for the first control.
 * @param uv Parameters of the shared vertex.
 * @return Corrected curve or no value if the active interval must change.
 */
std::optional<Curve> EditEnd(const Curve& curve, bool start, UV uv) {
    const auto  range = curve.Space().Range();
    const auto  t     = start ? range.x : range.y;
    const auto  p     = curve.Point(t);
    const Point target(uv, 0.);
    const auto  local = LocalCurvePoint(curve, target, t);
    if (!p || !local || !(local->distance_ < 1.1 * (1.e-12 + glm::distance(*p, target))) ||
        !SameAbscissa(t, local->parameter_)) {
        return {};
    }
    const auto              controls = curve.Controls();
    std::vector<glm::dvec4> edited(controls.begin(), controls.end());
    auto&                   end = start ? edited.front() : edited.back();
    if (end.w != 1.) {
        return {};
    }
    end = glm::dvec4(target, 1.);
    return Curve::Adopt(Basis(curve.Space()), std::move(edited));
}

/**
 * @brief Resolves regular near joins on the private projection candidate.
 * @param support Polynomial band with no internal creases.
 * @param u Actual longitudinal face domain.
 * @param uses Spatial uses with the shared vertices in loop order.
 * @param trims Candidate UV trims, discarded by the caller on failure.
 * @return False on a failed projection or an unsupported repair.
 */
bool JoinVariableCorners(
    const Surface&                   support,
    UV                               u,
    std::span<const VariableEdgeUse> uses,
    std::span<Curve>                 trims) {
    const auto* net = support.ControlNet();
    if (!net || uses.size() != trims.size() || uses.size() < 3 || !(u.x < u.y)) {
        return false;
    }
    const auto v = net->basis_[1].Range();
    const UV   low(u.x, v.x), high(u.y, v.y);
    for (std::size_t i = 0; i < uses.size(); ++i) {
        const auto  j      = i ? i - 1 : uses.size() - 1;
        const auto& vertex = uses[i].start_;
        if (!vertex || !std::isfinite(vertex->point_.x) || !std::isfinite(vertex->point_.y) ||
            !std::isfinite(vertex->point_.z) || !std::isfinite(vertex->tolerance_) ||
            vertex->tolerance_ < 0. || !std::isfinite(uses[i].edgeTolerance_) ||
            uses[i].edgeTolerance_ < 0. || !uses[i].curve_ || !uses[j].curve_ ||
            WorkScope::Cancelled()) {
            return false;
        }
        const bool   first = !uses[i].reversed_, other = uses[j].reversed_;
        const auto   a = trims[i].Controls(), b = trims[j].Controls();
        const UV     current(first ? a.front() : a.back()), previous(other ? b.front() : b.back());
        const double gap   = glm::distance(current, previous);
        const auto   scale = 1.e-12 * (1. + std::max(std::abs(current.x), std::abs(current.y)));
        if (gap <= scale || gap > std::min(u.y - u.x, v.y - v.x) / 20.) {
            continue;
        }
        if ((current.x == previous.x && DropPole::Collapsed(*net, 0, current.x)) ||
            (current.y == previous.y && DropPole::Collapsed(*net, 1, current.y))) {
            continue;
        }
        TensorEvaluator patch(*net, TensorEvaluator::Form::Polynomial);
        const auto      hit =
            MinimizePoint(patch, vertex->point_, glm::clamp(current, low, high), low, high, false);
        const double tolerance =
            std::max({vertex->tolerance_, uses[i].edgeTolerance_, uses[j].edgeTolerance_});
        if (!hit || !(hit->distance_ <= tolerance) ||
            std::abs(hit->uv_.x - current.x) >
                (net->basis_[0].Range().y - net->basis_[0].Range().x) / 2. ||
            std::abs(hit->uv_.y - current.y) > (v.y - v.x) / 2.) {
            return false;
        }
        const auto p = uses[i].curve_->Point(uses[i].interval_[first ? 0 : 1]);
        const auto q = uses[j].curve_->Point(uses[j].interval_[other ? 0 : 1]);
        Point      at;
        if (!p || !q || !patch.Position(hit->uv_, at) || !(glm::distance(*p, at) <= tolerance) ||
            !(glm::distance(*q, at) <= tolerance)) {
            return false;
        }
        auto left  = EditEnd(trims[i], first, hit->uv_);
        auto right = EditEnd(trims[j], other, hit->uv_);
        if (!left || !right) {
            return false;
        }
        trims[i] = std::move(*left);
        trims[j] = std::move(*right);
    }
    return true;
}

}

std::optional<std::vector<Curve>> ProjectVariableBoundary(
    const Surface&                   support,
    glm::dvec2                       u,
    std::span<const VariableEdgeUse> uses) {
    auto trims = ProjectVariableEdges(support, u, uses);
    if (!trims || !JoinVariableCorners(support, u, uses, *trims)) {
        return {};
    }
    return trims;
}

}
