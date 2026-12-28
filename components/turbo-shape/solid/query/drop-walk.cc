/**
 * @file drop-walk.cc
 * @brief Retains independent endpoints when subdividing projected curves.
 * @details Adapted from SmSurface::DropCurve and SmDropPt::GetNextPoint. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "drop-walk.h"

#include "drop-pole.h"
#include "solid/curve/curve-values.h"

#include <algorithm>
#include <cmath>

namespace XOS::TS::Solid::Detail {
namespace {

/**
 * @brief Evaluates both orders on the indicated spatial side.
 * @param edge Borrowed homogeneous spline.
 * @param t Native parameter.
 * @param left Use the preceding knot span at a split.
 * @param weighted Apply rational basis derivatives.
 * @return Position and derivatives or no value outside the domain.
 */
std::optional<std::array<glm::dvec3, 5>>
SpatialJet(const Curve& edge, double t, bool left, bool weighted) noexcept {
    const auto& basis = edge.Space();
    const auto  range = basis.Range();
    if (!(t >= range.x && t <= range.y)) {
        return {};
    }
    const auto                            span = basis.Span(t, left);
    std::array<std::array<double, 17>, 3> rows;
    if (!FillShortRows<true, true>(basis, span, t, rows)) {
        return {};
    }
    return ReduceCurve<2, glm::dvec3>(
        rows, edge.Controls().data() + span - basis.Degree(), basis.Degree(), weighted);
}

}

/**
 * @brief Checks the complete curve for nonunit weights once per run.
 * @param patch Surface cache.
 * @param edge Original spline.
 * @param low Lower UV bound.
 * @param high Upper UV bound.
 * @param tolerance UV tolerances for tangency repair.
 */
DropWalk::DropWalk(
    TensorEvaluator& patch,
    const Curve&     edge,
    glm::dvec2       low,
    glm::dvec2       high,
    glm::dvec2       tolerance) noexcept
    : patch_(patch),
      edge_(edge),
      low_(low),
      high_(high),
      tolerance_(tolerance),
      weighted_(std::ranges::any_of(edge.Controls(), [](const auto& p) { return p.w != 1.; })) {
}

/**
 * @brief Starts an open polynomial projection directly from the spatial curve.
 * @param parameter Initial curve parameter.
 * @param approximation Spatial approximation tolerance.
 * @return Search stages on success, leaving the previous walk intact on failure.
 */
std::optional<DropOrigin> DropWalk::BeginProjected(
    double parameter,
    double approximation) noexcept {
    const auto jet = SpatialJet(edge_, parameter, false, weighted_);
    if (!jet) {
        return {};
    }
    auto origin = DropOrigin::Find(patch_, (*jet)[0], low_, high_, approximation);
    if (!origin) {
        return {};
    }
    const auto start = DropPole::Start(patch_, origin->minimum_.uv_, (*jet)[1]);
    if (!start || !Begin(parameter, *start)) {
        return {};
    }
    return origin;
}

/**
 * @brief Evaluates an outgoing tangent without discarding an existing run on failure.
 * @param parameter Initial curve parameter.
 * @param uv Initial surface point.
 * @return True for a regular initial projection.
 */
bool DropWalk::Begin(double parameter, glm::dvec2 uv) noexcept {
    for (int i = 0; i < 2; ++i) {
        const auto range = patch_.Net().basis_[i].Range();
        if (!(range.x <= low_[i] && low_[i] < high_[i] && high_[i] <= range.y && uv[i] >= low_[i] &&
              uv[i] <= high_[i] && std::isfinite(tolerance_[i]) && tolerance_[i] >= 0.)) {
            return false;
        }
    }
    const auto jet = SpatialJet(edge_, parameter, false, weighted_);
    if (!jet) {
        return false;
    }
    const auto start = DropFrame::Project(patch_, parameter, uv, (*jet)[0], (*jet)[1], false);
    if (!start) {
        return false;
    }
    current_ = start;
    pending_.clear();
    return true;
}

/**
 * @brief Uses the forward curve acceleration and the incoming trial tangent.
 * @param end Trial parameter.
 * @return Local projection and its initial estimate on success.
 */
std::optional<DropStep> DropWalk::Trial(double end) {
    bool accepted;
    return Probe(end, 0., glm::dvec2(0.), accepted);
}

/**
 * @brief Uses the original incoming position for the normal-line distance.
 * @param end Trial endpoint parameter.
 * @param approximation Requested distance or zero when replaying all trials.
 * @param periods Native period per closed axis, zero on open axes.
 * @param accepted Whether this step may participate in a span.
 * @return Unmodified prediction and minimum before the endpoint quality test.
 */
std::optional<DropStep>
DropWalk::Probe(double end, double approximation, glm::dvec2 periods, bool& accepted) {
    accepted = false;
    if (!current_ || !(end > current_->start_.parameter_)) {
        return {};
    }
    const auto from = SpatialJet(edge_, current_->start_.parameter_, false, weighted_);
    const auto to   = SpatialJet(edge_, end, true, weighted_);
    if (!from || !to) {
        return {};
    }
    const auto step = DropStep::Solve(
        patch_, current_->start_, current_->surface_, (*from)[2], end, (*to)[0], low_, high_);
    if (!step) {
        return {};
    }
    auto uv = step->minimum_.uv_;
    for (int axis = 0; axis < 2; ++axis) {
        const double delta = uv[axis] - current_->start_.point_[axis];
        if (periods[axis] <= 0. || std::abs(delta) <= periods[axis] / 2.) {
            continue;
        }
        const auto& jet    = current_->surface_;
        const auto& along  = axis ? jet.dv_ : jet.du_;
        const auto& across = axis ? jet.du_ : jet.dv_;
        glm::dvec3  point;
        if (!patch_.Position(uv, point)) {
            return {};
        }
        const auto move     = glm::cross(point - jet.point_, across);
        const auto expected = delta * glm::cross(along, across);
        if (glm::dot(move, expected) < -2. * glm::dot(move, move)) {
            const auto range = patch_.Net().basis_[axis].Range();
            uv[axis]         = uv[axis] > (range.x + range.y) / 2. ? range.x : range.y;
            glm::dvec3 snapped;
            if (uv[axis] < low_[axis] || uv[axis] > high_[axis] || !patch_.Position(uv, snapped) ||
                glm::distance(snapped, point) > approximation) {
                return step;
            }
        }
    }
    const auto next = DropFrame::Project(patch_, end, uv, (*to)[0], (*to)[1], true);
    if (!next) {
        return {};
    }
    if (approximation > 0.) {
        const auto& n         = next->normal_;
        const auto& target    = (*to)[0];
        const auto  offset    = glm::dot(target - next->point_, n) / glm::dot(n, n);
        const auto  deviation = glm::distance(next->point_ + offset * n, target);
        if (!(deviation < approximation * std::max(1., offset))) {
            return step;
        }
    }
    accepted = true;
    if (!pending_.empty() && pending_.back().start_.parameter_ == end) {
        pending_.back() = *next;
    } else {
        pending_.push_back(*next);
    }
    DropFrame::Align(current_->start_, pending_.back().start_, low_, high_, tolerance_);
    return step;
}

/**
 * @brief Restores a complete state so an intervening midpoint cannot supply its normal.
 * @param parameter Parameter from an earlier successful trial.
 * @return True when the transition was applied.
 */
bool DropWalk::Accept(double parameter) noexcept {
    const auto it = std::find_if(pending_.rbegin(), pending_.rend(), [&](const auto& p) {
        return p.start_.parameter_ == parameter;
    });
    if (it == pending_.rend()) {
        return false;
    }
    current_ = *it;
    std::erase_if(pending_, [&](const auto& p) { return p.start_.parameter_ <= parameter; });
    return true;
}

}
