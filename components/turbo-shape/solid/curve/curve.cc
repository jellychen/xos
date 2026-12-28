/**
 * @file curve.cc
 * @brief Evaluates and refines homogeneous curves using knot-local operations.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "curve.h"

#include "curve-values.h"

#include "solid/nurbs/basis-rows.h"
#include "solid/nurbs/homogeneous.h"
#include "solid/nurbs/refinement.h"
#include "solid/nurbs/reverse-knots.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>
#include <stdexcept>

namespace XOS::TS::Solid {

/**
 * @brief Adopts the complete control polygon.
 * @param basis Validated knot data.
 * @param controls Polygon whose ownership is transferred.
 */
Curve::Curve(Basis basis, std::vector<glm::dvec4>&& controls)
    : basis_(std::move(basis)), controls_(std::move(controls)) {
}

/**
 * @brief Rejects nonfinite or dimensionally inconsistent control polygons.
 * @param basis Spline space.
 * @param controls Homogeneous points.
 * @return A self-contained curve on success.
 */
std::optional<Curve> Curve::Create(const Basis& basis, std::span<const glm::dvec4> controls) {
    if (controls.size() != basis.Count() || !Detail::ValidControls(controls)) {
        return {};
    }
    return Curve(basis, {controls.begin(), controls.end()});
}

/**
 * @brief Creates a clamped curve from Euclidean controls, dropping exactly constant weights.
 * @param basis Full parameter space with no internal breaks.
 * @param controls Unweighted XYZ and weight W, each weight in [0.001, 100].
 * @return Owned curve or no value for unsupported input.
 */
std::optional<Curve> Curve::FromEuclidean(Basis basis, std::vector<glm::dvec4> controls) {
    if (controls.empty() || controls.size() != basis.Count() || !basis.IsClamped()) {
        return {};
    }
    const auto knots = basis.Knots();
    for (std::size_t i = basis.Degree() + 1; i < basis.Count(); ++i) {
        if (knots[i] == knots[i + basis.Degree()]) {
            return {};
        }
    }
    bool rational = false;
    for (const auto& p : controls) {
        if (!(p.w >= .001 && p.w <= 100.)) {
            return {};
        }
        rational |= p.w != controls.front().w;
    }
    for (auto& p : controls) {
        if (rational) {
            p = glm::dvec4(glm::dvec3(p) * p.w, p.w);
        } else {
            p.w = 1.;
        }
    }
    return Adopt(std::move(basis), std::move(controls));
}

/**
 * @brief Transfers existing spline storage after checking the full polygon.
 * @param basis Owned knot space.
 * @param controls Owned homogeneous polygon.
 * @return Complete curve or no value on invalid data.
 */
std::optional<Curve> Curve::Adopt(Basis&& basis, std::vector<glm::dvec4>&& controls) {
    if (controls.size() != basis.Count() || !Detail::ValidControls(controls)) {
        return {};
    }
    return Curve(std::move(basis), std::move(controls));
}

/**
 * @brief Converts a pair of points into a degree-one spline.
 * @param from First point.
 * @param to Second point.
 * @return Raw segment for finite coordinates, including equal endpoints.
 */
std::optional<Curve> Curve::Line(const glm::dvec3& from, const glm::dvec3& to) {
    if (!Detail::Finite(from) || !Detail::Finite(to)) {
        return {};
    }
    return Curve(
        *Basis::Uniform(1),
        {
            {from, 1.},
            {  to, 1.}
    });
}

/**
 * @brief Adds the displacement once before constructing the polynomial line.
 * @param from Start position.
 * @param displacement Vector from the start to the end.
 * @return Raw spline when both resulting endpoints are finite.
 */
std::optional<Curve> Curve::LineFromVector(const glm::dvec3& from, const glm::dvec3& displacement) {
    return Line(from, from + displacement);
}

/**
 * @brief Keeps a collapsed reference line out of modeling operations.
 * @param from Start position.
 * @param to End position.
 * @return A line between distinct finite positions or no value.
 */
std::optional<Curve> Curve::LineChecked(const glm::dvec3& from, const glm::dvec3& to) {
    return from == to ? std::nullopt : Line(from, to);
}

/**
 * @brief Builds rational spans no longer than a quarter turn.
 * @param center Circle center.
 * @param radius Initial radial direction and length.
 * @param normal Plane normal.
 * @param angle Signed turn in radians.
 * @return A quadratic spline with exact endpoint closure for a full turn.
 */
std::optional<Curve> Curve::Arc(
    const glm::dvec3& center,
    const glm::dvec3& radius,
    const glm::dvec3& normal,
    double            angle) {
    constexpr double kQuarter = std::numbers::pi * .5;
    if (!(std::abs(angle) > 0. && std::abs(angle) <= 4. * kQuarter)) {
        return {};
    }
    return Arc(center, radius, normal, angle, unsigned(std::ceil(std::abs(angle) / kQuarter)));
}

/**
 * @brief Constructs an arc with an explicit rational parameterization.
 * @param center Circle center.
 * @param radius Start vector from the center.
 * @param normal Oriented rotation axis.
 * @param angle Signed sweep in radians.
 * @param spans One to four spans, each shorter than half a turn.
 * @return A unit-domain spline or no value for invalid geometry or subdivision.
 */
std::optional<Curve> Curve::Arc(
    const glm::dvec3& center,
    const glm::dvec3& radius,
    const glm::dvec3& normal,
    double            angle,
    unsigned          spans) {
    constexpr double kTau   = 2. * std::numbers::pi;
    const double     length = glm::length(radius), height = glm::length(normal);
    if (!(length > 0. && height > 0. && std::abs(angle) > 0. && std::abs(angle) <= kTau) ||
        !std::isfinite(length) || !std::isfinite(height) || !Detail::Finite(center)) {
        return {};
    }
    const auto axis = normal / height;
    if (std::abs(glm::dot(radius, axis)) > 1.e-12 * length) {
        return {};
    }
    const auto ortho = glm::cross(axis, radius);
    if (!spans || spans > 4 || std::abs(angle) >= spans * std::numbers::pi) {
        return {};
    }
    const double            half = angle / (2 * spans), weight = std::cos(half);
    std::vector<glm::dvec4> controls;
    std::vector<double>     knots{0., 0., 0.};
    controls.reserve(2 * spans + 1);
    knots.reserve(2 * spans + 4);
    for (unsigned i = 0; i <= 2 * spans; ++i) {
        const double w = (i % 2) ? weight : 1., t = i * half;
        const auto   offset = std::cos(t) * radius + std::sin(t) * ortho;
        controls.emplace_back(center * w + offset, w);
        if (i && !(i % 2)) {
            knots.insert(knots.end(), 2, double(i) / (2 * spans));
        }
    }
    knots.push_back(1.);
    if (std::abs(angle) == kTau) {
        controls.back() = controls.front();
    }
    if (!Detail::ValidControls(controls)) {
        return {};
    }
    return Curve(*Basis::Create(2, knots), std::move(controls));
}

/**
 * @brief Checks both the position and weight of a potential seam.
 * @return Whether the profile supports wrapping.
 */
bool Curve::IsClosed() const noexcept {
    return basis_.IsClamped() &&
           Detail::SameEnd(controls_.front(), controls_.back(), Detail::Extent(controls_));
}

/**
 * @brief Evaluates the Cartesian poles with rational basis derivatives.
 * @param t Parameter of the supporting polynomial.
 * @param order Highest derivative.
 * @param left Select the preceding span at a break.
 * @return Finite derivatives or failure if the denominator cannot be resolved.
 */
std::optional<std::array<glm::dvec3, 5>> Curve::Jet(double t, unsigned order, bool left)
    const noexcept {
    return Detail::CurveDerivatives<glm::dvec3>(basis_, controls_, t, order, left, true);
}

/**
 * @brief Evaluates the position alone.
 * @param t Native parameter.
 * @return Cartesian coordinates on success.
 */
std::optional<glm::dvec3> Curve::Point(double t) const noexcept {
    return Detail::CurvePoint<glm::dvec3>(basis_, controls_, t, false, true);
}

/**
 * @brief Evaluates one-sided tangents without moving the parameter by an epsilon.
 * @param t Parameter of interest.
 * @return Ordered limiting derivatives or no value at a singularity.
 */
std::optional<std::pair<glm::dvec3, glm::dvec3>> Curve::Sides(double t) const noexcept {
    const auto a = Jet(t, 1, true), b = Jet(t, 1);
    if (!a || !b) {
        return {};
    }
    return std::pair{(*a)[1], (*b)[1]};
}

/**
 * @brief Inserts a single knot by Boehm interpolation in projective space.
 * @param t Requested knot.
 * @return Refined profile, leaving this curve intact on every path.
 */
std::optional<Curve> Curve::Insert(double t) const {
    Detail::Refinement edit;
    auto               basis = edit.Insert(basis_, t);
    if (!basis) {
        return {};
    }
    std::vector<glm::dvec4> polygon(basis->Count());
    edit.Apply(controls_.data(), polygon.data());
    if (!Detail::ValidControls(polygon)) {
        return {};
    }
    return Curve(std::move(*basis), std::move(polygon));
}

/**
 * @brief Clamps the boundary spans with the original parameter values.
 * @param start Lower trim parameter.
 * @param end Upper trim parameter.
 * @return Trimmed curve with its original parameterization.
 */
std::optional<Curve> Curve::Segment(double start, double end) const {
    Detail::Refinement edit;
    auto               basis = edit.Segment(basis_, start, end);
    if (!basis) {
        return {};
    }
    std::vector<glm::dvec4> polygon(basis->Count());
    edit.Apply(controls_.data(), polygon.data());
    if (!Detail::ValidControls(polygon)) {
        return {};
    }
    return Curve(std::move(*basis), std::move(polygon));
}

/**
 * @brief Splits the control polygon with one shared N_CrvSplit interpolation table.
 * @param t Interior cut parameter.
 * @return Clamped pieces before and after the cut.
 */
std::optional<std::pair<Curve, Curve>> Curve::Split(double t) const {
    const auto   range     = basis_.Range();
    const double tolerance = (range.y - range.x) * 1.e-6;
    const auto   knots     = basis_.Knots();
    auto         first     = std::lower_bound(
        knots.begin() + basis_.Degree(), knots.begin() + basis_.Count() + 1, t - tolerance);
    for (; first != knots.begin() + basis_.Count() + 1 && *first <= t + tolerance; ++first) {
        if (std::abs(*first - t) < tolerance) {
            t = *first;
            break;
        }
    }
    if (!(range.x < t && t < range.y)) {
        return {};
    }
    const auto degree = basis_.Degree();
    const auto span   = basis_.Span(t);
    auto       begin  = span + 1;
    while (begin && knots[begin - 1] == t) {
        --begin;
    }
    const auto mult = span + 1 - begin;
    if (!basis_.IsClamped() || mult > degree) {
        auto left = Segment(range.x, t), right = Segment(t, range.y);
        if (!left || !right) {
            return {};
        }
        return std::pair{std::move(*left), std::move(*right)};
    }
    const auto          start = span - degree;
    const auto          depth = degree - mult;
    std::vector<double> leftKnots(begin + degree + 1, t);
    std::copy_n(knots.begin(), begin, leftKnots.begin());
    std::vector<double> rightKnots(knots.size() - start, t);
    std::copy(knots.begin() + span + 1, knots.end(), rightKnots.begin() + degree + 1);
    auto left  = Basis::Adopt(degree, std::move(leftKnots));
    auto right = Basis::Adopt(degree, std::move(rightKnots));
    if (!left || !right) {
        return {};
    }

    std::vector<glm::dvec4> head(begin), tail(controls_.size() - start);
    std::copy_n(controls_.begin(), start + 1, head.begin());
    std::copy(controls_.begin() + begin - 1, controls_.end(), tail.begin() + depth);
    std::array<glm::dvec4, 17> row;
    std::copy_n(controls_.begin() + start, depth + 1, row.begin());
    for (std::size_t level = 1; level <= depth; ++level) {
        const auto last = depth - level;
        for (std::size_t j = 0; j <= last; ++j) {
            const double lo    = knots[start + level + j];
            const double alpha = (t - lo) / (knots[span + 1 + j] - lo);
            row[j]             = alpha * row[j + 1] + (1. - alpha) * row[j];
        }
        head[start + level] = row[0];
        tail[last]          = row[last];
    }
    if (!Detail::ValidControls(head) || !Detail::ValidControls(tail)) {
        return {};
    }
    return std::pair{
        Curve(std::move(*left), std::move(head)), Curve(std::move(*right), std::move(tail))};
}

/**
 * @brief Joins the two clamped restrictions of a closed curve in cyclic order.
 * @param start New seam strictly inside the original interval.
 * @return Full turn on [start, start + period] or failure for a noncoincident seam.
 */
std::optional<Curve> Curve::Restart(double start) const {
    auto pieces = Split(start);
    if (!pieces || !std::ranges::all_of(controls_, [](const auto& p) { return p.w > 0.; })) {
        return {};
    }

    /*
     * Enclose each Cartesian coordinate of both ends after one rounded weight
     * multiplication and one division. A large coordinate on a different axis
     * cannot mask an actual gap here.
     */
    auto& [head, tail] = *pieces;
    const auto a = tail.controls_.back(), b = head.controls_.front();
    const auto bound = [](double x, double w, double direction) {
        return std::nextafter(std::nextafter(x, direction) / w, direction);
    };
    constexpr auto kInfinity = std::numeric_limits<double>::infinity();
    for (int i = 0; i < 3; ++i) {
        const auto lo = bound(a[i], a.w, -kInfinity), hi = bound(a[i], a.w, kInfinity);
        const auto low = bound(b[i], b.w, -kInfinity), high = bound(b[i], b.w, kInfinity);
        if (!std::isfinite(std::min(lo, low)) || !std::isfinite(std::max(hi, high)) || lo > high ||
            low > hi) {
            return {};
        }
    }

    /*
     * The shared control needs degree seam knots. Rescale every control in
     * the head by the same factor to preserve its rational parameterization.
     */
    const auto          range  = basis_.Range();
    const auto          period = range.y - range.x, ratio = a.w / b.w;
    const auto          first = tail.basis_.Knots(), second = head.basis_.Knots();
    std::vector<double> knots;
    knots.reserve(first.size() + second.size() - basis_.Degree() - 2);
    knots.insert(knots.end(), first.begin(), first.end() - 1);
    for (const double t : second.subspan(basis_.Degree() + 1)) {
        knots.push_back(t + period);
    }
    auto space = Basis::Adopt(basis_.Degree(), std::move(knots));
    if (!space) {
        return {};
    }
    auto& polygon = tail.controls_;
    polygon.reserve(space->Count());
    for (const auto p : head.Controls().subspan(1)) {
        const auto h = p * ratio;
        if (!(h.w > 0.)) {
            return {};
        }
        polygon.push_back(h);
    }
    if (polygon.size() != space->Count() || !Detail::ValidControls(polygon)) {
        return {};
    }
    return Curve(std::move(*space), std::move(polygon));
}

/**
 * @brief Splits at each distinct interior knot and skips zero-length spans.
 * @return Ordered rational Bezier spans, or empty on failure.
 */
std::vector<Curve> Curve::BezierPieces() const {
    std::vector<Curve> result;
    const auto         knots = basis_.Knots();
    for (std::size_t i = basis_.Degree(); i < basis_.Count(); ++i) {
        if (knots[i] == knots[i + 1]) {
            continue;
        }
        auto piece = Segment(knots[i], knots[i + 1]);
        if (!piece) {
            return {};
        }
        result.push_back(std::move(*piece));
    }
    return result;
}

/**
 * @brief Reverses controls and the full knot vector without discarding arithmetic failures.
 * @return The unvalidated arrays of the original algorithm.
 */
CurveData Curve::ReversedData() const {
    return {
        basis_.Degree(),
        Detail::ReverseKnots(basis_.Knots()),
        {controls_.rbegin(), controls_.rend()}
    };
}

/**
 * @brief Reverses the entire spline in the parameter convention of N_CrvReverse.
 * @return Curve with reversed homogeneous controls and reflected knots.
 * @throws std::domain_error If the original arithmetic produces an invalid basis.
 */
Curve Curve::Reversed() const {
    auto reversed = Detail::ReverseBasis(basis_, false);
    if (!reversed) {
        throw std::domain_error("Unrepresentable reversed knot sequence");
    }
    return Curve(std::move(*reversed), {controls_.rbegin(), controls_.rend()});
}

/**
 * @brief Rejects invalid or coalesced knots before a reversed profile can be used.
 * @return Reversed profile or no value if a knot interval disappears.
 */
std::optional<Curve> Curve::ReversedChecked() const {
    auto reversed = Detail::ReverseBasis(basis_, true);
    if (!reversed) {
        return {};
    }
    return Curve(std::move(*reversed), {controls_.rbegin(), controls_.rend()});
}

}
