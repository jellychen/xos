/**
 * @file elevation-check.cc
 * @brief Encloses degree and knot changes and interpolation errors in model units.
 * @details Uses the rational displacement bound of SolidCore crv_deviation. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "basis-rows.h"
#include "bezier-span.h"
#include "binomial.h"
#include "degree-span.h"
#include "interpolate.h"

#include "solid/curve/joints.h"
#include "solid/curve/rim-span.h"
#include "solid/surface/surface.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace XOS::TS::Solid {

namespace {
using Interval    = Detail::RimInterval;
using Coefficient = Detail::RimPole;
using Polygon     = std::array<Coefficient, 17>;
using Pole        = glm::dvec4;

/**
 * @brief Encloses a de Boor step, retaining exact copies at the limits.
 * @param left Lower-index coefficient.
 * @param right Higher-index coefficient replaced by the blend.
 * @param low First supporting knot.
 * @param t Inserted knot.
 * @param high Last supporting knot.
 * @return False for an unresolved normalized parameter.
 */
bool Blend(
    const Coefficient& left,
    Coefficient&       right,
    double             low,
    double             t,
    double             high) noexcept {
    if (!(low <= t && t <= high && low < high)) {
        return false;
    }
    if (t == low) {
        right = left;
    } else if (t != high) {
        const auto base     = Interval::At(low);
        auto       fraction = (Interval::At(t) - base) / (Interval::At(high) - base);
        if (!fraction.Clip()) {
            return false;
        }
        auto other = Interval::At(1.) - fraction;
        if (!other.Clip()) {
            return false;
        }
        right = Detail::BlendRimPoles(left, right, other, fraction);
    }
    return true;
}

/**
 * @brief Extracts one enclosed Bezier polygon directly from a strided tensor line.
 * @param space Corresponding knot direction.
 * @param index Active knot interval.
 * @param low Start of the common subinterval.
 * @param high End of the common subinterval.
 * @param line First control of the line.
 * @param stride Distance between consecutive controls.
 * @param origin Shared model-space translation for the two local polygons.
 * @param out Local interval coefficients.
 * @return True for an enclosed nonempty interval.
 */
bool Extract(
    const Basis&      space,
    std::size_t       index,
    double            low,
    double            high,
    const Pole*       line,
    std::size_t       stride,
    const glm::dvec3& origin,
    Polygon&          out) noexcept {
    const auto p     = space.Degree();
    const auto knots = space.Knots();
    for (unsigned i = 0; i <= p; ++i) {
        const auto& h = line[(index - p + i) * stride];
        for (unsigned d = 0; d < 3; ++d) {
            const double moved = std::fma(-origin[d], h.w, h[d]);
            out[i][d]          = Interval::Out(moved, moved);
        }
        out[i][3] = Interval::At(h.w);
    }
    return Detail::BezierSpan(knots, p, index, low, high, out, Blend);
}

/**
 * @brief Encloses one degree-elevated Bernstein coefficient in a shared basis.
 * @param source Original enclosed coefficients.
 * @param p Degree before elevation.
 * @param q Degree used for the comparison, at least p.
 * @param i Target coefficient index.
 * @return Full homogeneous coefficient in the common degree.
 */
Coefficient RaisedCoefficient(const Polygon& source, unsigned p, unsigned q, unsigned i) noexcept {
    if (p == q) {
        return source[i];
    }
    constexpr auto& kChoose = Detail::kPascal;
    const auto      delta   = q - p;
    Coefficient     value{};
    for (unsigned j = i > delta ? i - delta : 0; j <= std::min(i, p); ++j) {
        const auto weight =
            Interval::At(kChoose[p][j] * kChoose[delta][i - j]) / Interval::At(kChoose[q][i]);
        for (unsigned d = 0; d < 4; ++d) {
            value[d] = value[d] + weight * source[j][d];
        }
    }
    return value;
}

/**
 * @brief Compares homogeneous coefficients on the same raised Bezier interval.
 * @param source Enclosed source controls.
 * @param target Enclosed candidate controls.
 * @param p Source degree.
 * @param q Target degree.
 * @param bounds Source Cartesian hull and target weight range.
 * @param tolerance Positive maximum displacement.
 * @return True if every coefficient certifies the displacement limit.
 */
bool WithinBound(
    const Polygon&     source,
    const Polygon&     target,
    unsigned           p,
    unsigned           q,
    const Coefficient& bounds,
    double             tolerance) noexcept {
    for (unsigned i = 0; i <= q; ++i) {
        const auto value = RaisedCoefficient(source, p, q, i);
        /*
         * For input P and candidate Q, Q-P = (deltaXYZ - P*deltaW) / Wq.
         * Both parameter directions use nonnegative partition-of-unity weights.
         * A row contributes only where the source point lies in the hull of its
         * overlapping rows. Subtracting the same origin from P and both polygons
         * cancels exactly in this identity, even when each row has its own origin.
         */
        const auto dw      = target[i][3] - value[3];
        auto       squared = Interval::At(0.);
        for (unsigned d = 0; d < 3; ++d) {
            const auto movement = (target[i][d] - value[d] - bounds[d] * dw) / bounds[3];
            if (!movement.Valid()) {
                return false;
            }
            squared = squared + movement.Square();
        }
        if (!squared.Valid() || !(Interval::Up(std::sqrt(squared.hi_)) <= tolerance)) {
            return false;
        }
    }
    return true;
}

/**
 * @brief Tests the common refinement in increasing degree order for either edit direction.
 * @param source Lower degree knot space.
 * @param target Higher degree space containing all source breaks.
 * @param before Lower degree controls.
 * @param after Higher degree controls.
 * @param stride Control spacing in the selected direction.
 * @param crossDegree Degree of the unchanged direction, or zero for a curve.
 * @param tolerance Positive displacement budget in model units.
 * @return True only for certified positive-weight geometry.
 */
bool Verified(
    const Basis&          source,
    const Basis&          target,
    std::span<const Pole> before,
    std::span<const Pole> after,
    std::size_t           stride,
    unsigned              crossDegree,
    double                tolerance) noexcept {
    const auto p = source.Degree(), q = target.Degree();
    if (p == q && source == target && std::ranges::equal(before, after)) {
        return true;
    }
    Interval weights = Interval::At(after.front().w);
    for (const auto& h : after) {
        if (!(h.w > 0.)) {
            return false;
        }
        weights.lo_ = std::min(weights.lo_, h.w);
        weights.hi_ = std::max(weights.hi_, h.w);
    }

    const auto knots = source.Knots(), elevated = target.Knots();
    const auto lines = before.size() / source.Count();
    const auto read = stride == 1 ? source.Count() : 1, write = stride == 1 ? target.Count() : 1;
    Polygon    original, candidate;
    /*
     * A reduction may remove a simple knot entirely. Restrict the lower
     * polygon to each original interval before comparing its coefficients.
     */
    std::size_t i = p;
    for (std::size_t j = q; j < target.Count(); ++j) {
        const double low = elevated[j], high = elevated[j + 1];
        if (low == high) {
            continue;
        }
        while (i < source.Count() && knots[i + 1] <= low) {
            ++i;
        }
        if (i >= source.Count() || knots[i] > low || knots[i + 1] < high) {
            return false;
        }
        for (std::size_t line = 0; line < lines; ++line) {
            const auto& first  = before[line * read + (i - p) * stride];
            const auto  origin = glm::dvec3(first) / first.w;
            Coefficient bounds{};
            bounds[3]        = weights;
            const auto start = line > crossDegree ? line - crossDegree : 0;
            const auto end   = std::min(lines, line + crossDegree + 1);
            for (auto row = start; row < end; ++row) {
                for (auto k = i - p; k <= i; ++k) {
                    const auto& h = before[row * read + k * stride];
                    for (unsigned d = 0; d < 3; ++d) {
                        const auto value =
                            Interval::At(h[d]) / Interval::At(h.w) - Interval::At(origin[d]);
                        if (!value.Valid()) {
                            return false;
                        }
                        bounds[d].lo_ = std::min(bounds[d].lo_, value.lo_);
                        bounds[d].hi_ = std::max(bounds[d].hi_, value.hi_);
                    }
                }
            }
            if (!Extract(
                    source, i, low, high, before.data() + line * read, stride, origin, original) ||
                !Extract(
                    target, j, low, high, after.data() + line * write, stride, origin, candidate) ||
                !WithinBound(original, candidate, p, q, bounds, tolerance)) {
                return false;
            }
        }
    }
    return true;
}

/**
 * @brief Certifies a joint U and V reduction on every original active cell.
 * @param original Input tensor with the finer partition.
 * @param candidate Knot-subset tensor with equal or lower degrees.
 * @param tolerance Maximum Cartesian displacement.
 * @return True only when both directions admit a common enclosed Bezier net.
 */
bool VerifyCells(const Tensor& original, const Tensor& candidate, double tolerance) noexcept {
    const auto& [u, v]        = original.basis_;
    const auto& [a, b]        = candidate.basis_;
    const auto              p = u.Degree(), q = v.Degree();
    const auto              x = u.Knots(), y = v.Knots();
    std::array<Polygon, 17> left, right;
    const auto              lowerU = a.Degree(), lowerV = b.Degree();
    std::size_t             row = lowerV;
    for (std::size_t j = q; j < v.Count(); ++j) {
        if (y[j] == y[j + 1]) {
            continue;
        }
        while (row < b.Count() && b.Knots()[row + 1] <= y[j]) {
            ++row;
        }
        if (row == b.Count()) {
            return false;
        }
        std::size_t col = lowerU;
        for (std::size_t i = p; i < u.Count(); ++i) {
            if (x[i] == x[i + 1]) {
                continue;
            }
            while (col < a.Count() && a.Knots()[col + 1] <= x[i]) {
                ++col;
            }
            if (col == a.Count()) {
                return false;
            }

            /*
             * Use one origin across both directions. Intervals enclose both
             * extraction stages, including the original tensor's weight hull.
             */
            const auto& h0     = original.controls_[(j - q) * u.Count() + i - p];
            const auto  origin = glm::dvec3(h0) / h0.w;
            Coefficient bounds{};
            bounds[3] = Interval::At(h0.w);
            for (unsigned k = 0; k <= q; ++k) {
                const auto* src = original.controls_.data() + (j - q + k) * u.Count();
                if (!Extract(u, i, x[i], x[i + 1], src, 1, origin, left[k])) {
                    return false;
                }
                for (unsigned h = 0; h <= p; ++h) {
                    const auto w  = src[i - p + h].w;
                    bounds[3].lo_ = std::min(bounds[3].lo_, w);
                    bounds[3].hi_ = std::max(bounds[3].hi_, w);
                }
            }
            for (unsigned k = 0; k <= lowerV; ++k) {
                const auto* dst = candidate.controls_.data() + (row - lowerV + k) * a.Count();
                if (!Extract(a, col, x[i], x[i + 1], dst, 1, origin, right[k])) {
                    return false;
                }
                for (unsigned h = 0; h <= lowerU; ++h) {
                    const auto& ref = dst[col - lowerU + h];
                    for (unsigned d = 0; d < 3; ++d) {
                        const auto value =
                            Interval::At(ref[d]) / Interval::At(ref.w) - Interval::At(origin[d]);
                        if (!value.Valid()) {
                            return false;
                        }
                        bounds[d].lo_ = std::min(bounds[d].lo_, value.lo_);
                        bounds[d].hi_ = std::max(bounds[d].hi_, value.hi_);
                    }
                }
            }
            Polygon before, after;
            for (unsigned h = 0; h <= p; ++h) {
                for (unsigned k = 0; k <= q; ++k) {
                    before[k] = left[k][h];
                }
                for (unsigned k = 0; k <= lowerV; ++k) {
                    after[k] = RaisedCoefficient(right[k], lowerU, p, h);
                }
                if (!Detail::BezierSpan(y, q, j, y[j], y[j + 1], before, Blend) ||
                    !Detail::BezierSpan(b.Knots(), lowerV, row, y[j], y[j + 1], after, Blend) ||
                    !WithinBound(after, before, lowerV, q, bounds, tolerance)) {
                    return false;
                }
            }
        }
    }
    return true;
}

/**
 * @brief Checks displacement in reverse degree order without changing the candidate.
 * @param original Higher degree curve with positive weights.
 * @param candidate Native reduction, possibly empty.
 * @param tolerance Maximum Cartesian displacement.
 * @return The original reduction record only when its weights and displacement pass.
 */
std::optional<Curve>
AcceptReduction(const Curve& original, std::optional<Curve>&& candidate, double tolerance) {
    if (!candidate ||
        !std::ranges::all_of(candidate->Controls(), [](const Pole& h) { return h.w > 0.; }) ||
        !Verified(
            candidate->Space(),
            original.Space(),
            candidate->Controls(),
            original.Controls(),
            1,
            0,
            tolerance)) {
        return {};
    }
    return std::move(candidate);
}

/**
 * @brief Compares a knot or degree reduction over the original spans.
 * @param original Input tensor.
 * @param sameDegree Whether degree changes are forbidden.
 * @param candidate Immutable candidate returned by the solver.
 * @param tolerance Maximum displacement in model units.
 * @return False on incompatible knots, uncommitted writes or an inconclusive bound.
 */
bool VerifyReduction(
    const Surface& original,
    bool           sameDegree,
    const Surface& candidate,
    double         tolerance) noexcept {
    const auto* a = original.ControlNet();
    const auto* b = candidate.ControlNet();
    bool        polynomial;
    if (!a || !b || !(tolerance >= 0. && std::isfinite(tolerance)) ||
        !Detail::DegreeWeights(a->controls_, polynomial) ||
        !Detail::DegreeWeights(b->controls_, polynomial)) {
        return false;
    }
    for (unsigned axis = 0; axis < 2; ++axis) {
        const auto& x = a->basis_[axis];
        const auto& y = b->basis_[axis];
        if (x.Degree() < y.Degree() || (sameDegree && x.Degree() != y.Degree()) ||
            x.Range() != y.Range() || !Detail::DegreeSpanCount(x) || !Detail::DegreeSpanCount(y) ||
            !std::ranges::includes(x.Knots(), y.Knots())) {
            return false;
        }
    }
    if (a->basis_ == b->basis_) {
        return a == b || a->controls_ == b->controls_;
    }
    if (a->basis_[0] != b->basis_[0] && a->basis_[1] != b->basis_[1]) {
        return VerifyCells(*a, *b, tolerance);
    }
    const unsigned axis = a->basis_[0] == b->basis_[0];
    return Verified(
        b->basis_[axis],
        a->basis_[axis],
        b->controls_,
        a->controls_,
        axis ? a->basis_[0].Count() : 1,
        a->basis_[1 - axis].Degree(),
        tolerance);
}

/**
 * @brief Encloses the homogeneous spline value at every station before a model edit.
 * @param curve Borrowed positive-weight candidate.
 * @param parameters Original parameters, including the two endpoints.
 * @param points Original Cartesian or weighted samples.
 * @param tolerance Cartesian distance in model units.
 * @return True when the enclosed and evaluated positions both satisfy the limit.
 */
template <class Sample>
bool MatchesStations(
    const Curve&            curve,
    std::span<const double> parameters,
    std::span<const Sample> points,
    double                  tolerance) noexcept {
    const auto& basis    = curve.Space();
    const auto  knots    = basis.Knots();
    const auto  controls = curve.Controls();
    bool        polynomial;
    if (!(tolerance >= 0. && std::isfinite(tolerance)) || parameters.size() < 2 ||
        points.size() != parameters.size() || parameters.front() != basis.Range().x ||
        parameters.back() != basis.Range().y || !Detail::DegreeSpanCount(basis) ||
        !Detail::MatchingEndSpans(basis) || !Detail::DegreeWeights(controls, polynomial)) {
        return false;
    }
    const auto p = basis.Degree();
    for (std::size_t i = 0; i < points.size(); ++i) {
        const double t = parameters[i];
        if ((i && !(t > parameters[i - 1])) || !(t <= parameters.back())) {
            return false;
        }
        const auto span = basis.Span(t);
        Polygon    net;
        for (unsigned j = 0; j <= p; ++j) {
            net[j] = Detail::EncloseRimPole(controls[span - p + j]);
        }
        for (unsigned level = 1; level <= p; ++level) {
            for (unsigned j = p; j >= level; --j) {
                if (!Blend(
                        net[j - 1], net[j], knots[span - p + j], t, knots[span + 1 + j - level])) {
                    return false;
                }
            }
        }
        const auto sample = curve.Point(t);
        if (!sample) {
            return false;
        }
        auto exact = Interval::At(0.), evaluated = Interval::At(0.);
        for (unsigned d = 0; d < 3; ++d) {
            auto target = Interval::At(points[i][d]);
            if constexpr (Sample::length() == 4) {
                target = target / Interval::At(points[i].w);
            }
            const auto difference = net[p][d] / net[p][3] - target;
            const auto observed   = Interval::At((*sample)[d]) - target;
            if (!difference.Valid() || !observed.Valid()) {
                return false;
            }
            exact     = exact + difference.Square();
            evaluated = evaluated + observed.Square();
        }
        if (!exact.Valid() || !evaluated.Valid() ||
            !(Interval::Up(std::sqrt(std::max(exact.hi_, evaluated.hi_))) <= tolerance)) {
            return false;
        }
    }
    return true;
}
}

/**
 * @brief Checks Cartesian position only at the supplied interpolation stations.
 * @param curve Raw candidate, never modified.
 * @param parameters Strictly increasing native parameters spanning the full domain.
 * @param points Input Cartesian positions.
 * @param tolerance Maximum station displacement in model units.
 * @return False for invalid weights, mismatched end support or an inconclusive bound.
 */
bool IsInterpolationWithin(
    const Curve&                curve,
    std::span<const double>     parameters,
    std::span<const glm::dvec3> points,
    double                      tolerance) noexcept {
    return MatchesStations(curve, parameters, points, tolerance);
}

/**
 * @brief Checks Cartesian position only at the supplied interpolation stations.
 * @param curve Raw candidate, never modified.
 * @param parameters Strictly increasing native parameters spanning the full domain.
 * @param points Input homogeneous positions with positive weights.
 * @param tolerance Maximum station displacement in model units.
 * @return False for invalid weights, mismatched end support or an inconclusive bound.
 */
bool IsInterpolationWithin(
    const Curve&                curve,
    std::span<const double>     parameters,
    std::span<const glm::dvec4> points,
    double                      tolerance) noexcept {
    return MatchesStations(curve, parameters, points, tolerance);
}

/**
 * @brief Checks knot removal without accepting degree changes.
 * @param candidate Raw result of tensor knot removal.
 * @param tolerance Maximum Cartesian displacement.
 * @return True only for a verified positive-weight candidate.
 */
bool Surface::IsKnotRemovalWithin(const Surface& candidate, double tolerance) const noexcept {
    return VerifyReduction(*this, true, candidate, tolerance);
}

/**
 * @brief Applies the Cartesian check to the single-axis native reduction.
 * @param axis Zero for U, one for V.
 * @param tolerance Maximum Cartesian displacement.
 * @return Certified native result or empty on refusal or failed verification.
 */
Surface Surface::ReduceDegreeOnceChecked(unsigned axis, double tolerance) const {
    auto result = ReduceDegreeOnce(axis, tolerance);
    if (!VerifyReduction(*this, false, result, tolerance)) {
        return {};
    }
    return result;
}

/**
 * @brief Certifies the final alternating reduction directly against the original.
 * @param tolerance Maximum Cartesian displacement.
 * @return Certified native result or empty on failure.
 */
Surface Surface::ReduceDegreeChecked(double tolerance) const {
    auto result = ReduceDegree(tolerance);
    if (!VerifyReduction(*this, false, result, tolerance)) {
        return {};
    }
    return result;
}

/**
 * @brief Certifies Cartesian displacement over the original, finer knot partition.
 * @param curve Original continuous clamped spline.
 * @param candidate Native knot removal result.
 * @param tolerance Finite nonnegative distance in model units.
 * @param constraints Native positions and tangent limits that must remain unchanged.
 * @return True only for a verified positive-weight candidate.
 */
bool IsKnotRemovalWithin(
    const Curve&                    curve,
    const Curve&                    candidate,
    double                          tolerance,
    std::span<const KnotConstraint> constraints) noexcept {
    const auto& original = curve.Space();
    const auto& reduced  = candidate.Space();
    bool        polynomial;
    if (!(tolerance >= 0. && std::isfinite(tolerance)) || original.Degree() != reduced.Degree() ||
        !Detail::DegreeSpanCount(original) || !Detail::DegreeSpanCount(reduced) ||
        original.Range() != reduced.Range() ||
        !std::ranges::includes(original.Knots(), reduced.Knots()) ||
        !Detail::DegreeWeights(candidate.Controls(), polynomial) ||
        !Detail::DegreeWeights(curve.Controls(), polynomial)) {
        return false;
    }
    /*
     * SMLib uses open support windows. At an endpoint or a repeated
     * interior knot that rule alone can let a tangent change.
     */
    const auto domain = original.Range();
    for (const auto& [t, kind] : constraints) {
        using Kind = KnotConstraint::Kind;
        if (!(t >= domain.x && t <= domain.y) || kind < Kind::POINT || kind > Kind::BOTH) {
            return false;
        }
        if (kind != Kind::DERIVATIVE) {
            const auto position = curve.Point(t);
            if (!position || position != candidate.Point(t)) {
                return false;
            }
        }
        if (kind != Kind::POINT) {
            const auto tangent = curve.Sides(t);
            if (!tangent || tangent != candidate.Sides(t)) {
                return false;
            }
        }
    }
    return Verified(reduced, original, candidate.Controls(), curve.Controls(), 1, 0, tolerance);
}

/**
 * @brief Verifies the raw one-step reduction against every original interval.
 * @param curve Clamped positive-weight input.
 * @param tolerance Positive displacement budget in model units.
 * @return Verified reduction or no value.
 */
std::optional<Curve> ReduceDegreeOnceChecked(const Curve& curve, double tolerance) {
    if (!(tolerance > 0. && std::isfinite(tolerance))) {
        return {};
    }
    return AcceptReduction(curve, ReduceDegreeOnce(curve, tolerance), tolerance);
}

/**
 * @brief Checks the final repeated reduction against all original spans.
 * @param curve Clamped positive-weight input.
 * @param tolerance Positive displacement budget in model units.
 * @return Verified candidate or no value.
 */
std::optional<Curve> ReduceDegreeChecked(const Curve& curve, double tolerance) {
    if (!(tolerance > 0. && std::isfinite(tolerance))) {
        return {};
    }
    return AcceptReduction(curve, ReduceDegree(curve, tolerance), tolerance);
}

/**
 * @brief Checks the SMLib curve elevation without changing its poles.
 * @param curve Original spline.
 * @param degree Absolute target degree.
 * @param tolerance Positive displacement budget in model units.
 * @return Accepted curve or no value on failure.
 */
std::optional<Curve> ElevateDegreeChecked(const Curve& curve, unsigned degree, double tolerance) {
    if (!(tolerance > 0. && std::isfinite(tolerance))) {
        return {};
    }
    auto result = ElevateDegree(curve, degree);
    if (!result || !Verified(
                       curve.Space(),
                       result->Space(),
                       curve.Controls(),
                       result->Controls(),
                       1,
                       0,
                       tolerance)) {
        return {};
    }
    return result;
}

/**
 * @brief Checks the SMLib tensor elevation over both parameter directions.
 * @param axis Zero for U, one for V.
 * @param degree Absolute target degree.
 * @param tolerance Positive displacement budget in model units.
 * @return Accepted surface or empty handle on failure.
 */
Surface Surface::ElevateDegreeChecked(unsigned axis, unsigned degree, double tolerance) const {
    if (!(tolerance > 0. && std::isfinite(tolerance))) {
        return {};
    }
    auto        result = ElevateDegree(axis, degree);
    const auto* after  = result.ControlNet();
    if (!after) {
        return {};
    }
    const auto& before = *ControlNet();
    if (!Verified(
            before.basis_[axis],
            after->basis_[axis],
            before.controls_,
            after->controls_,
            axis ? before.basis_[0].Count() : 1,
            before.basis_[1 - axis].Degree(),
            tolerance)) {
        return {};
    }
    return result;
}

}
