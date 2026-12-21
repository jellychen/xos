/**
 * @file join.cc
 * @brief Joins spatial splines and assembles oriented chains of planar Bezier pieces.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#include "join.h"

#include "solid/nurbs/homogeneous.h"

#include <algorithm>
#include <cmath>
#include <deque>
#include <limits>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid {

namespace {
using Point  = glm::dvec3;
using UV     = glm::dvec2;
using Pole   = glm::dvec4;
using Member = std::pair<std::size_t, bool>;

/**
 * @brief Validates a continuous clamped spline for concatenation.
 * @param curve Candidate input.
 * @return True when endpoints correspond to positive-weight controls.
 */
bool CanJoin(const Curve& curve) noexcept {
    const auto& space = curve.Space();
    const auto  k     = space.Knots();
    if (space.Range() != UV(k.front(), k.back())) {
        return false;
    }
    for (std::size_t i = space.Degree() + 1; i < space.Count(); ++i) {
        if (k[i] == k[i - space.Degree()]) {
            return false;
        }
    }
    return std::ranges::all_of(
        curve.Controls(), [](Pole h) { return h.w > 0. && Detail::Finite(Point(h) / h.w); });
}

/**
 * @brief Reads either end in Cartesian coordinates.
 * @param curve Clamped spline.
 * @param end Selects the last endpoint.
 * @return Endpoint location.
 */
Point At(const Curve& curve, bool end) noexcept {
    const auto h = end ? curve.Controls().back() : curve.Controls().front();
    return Point(h) / h.w;
}

/**
 * @brief Recognizes monotone lines whose complete control hull stays within the segment tolerance.
 * @param curve Source spline.
 * @param a First endpoint.
 * @param b Last endpoint.
 * @param tol Allowed deviation from the line.
 * @return True if collapsing the controls preserves the path to tolerance.
 */
bool Straight(const Curve& curve, Point a, Point b, double tol) noexcept {
    const auto v      = b - a;
    const auto length = glm::length(v);
    if (!(std::isfinite(length) && length > 0.)) {
        return false;
    }
    const auto dir      = v / length;
    double     previous = 0.;
    for (auto h : curve.Controls()) {
        const auto delta = Point(h) / h.w - a;
        const auto s     = std::clamp(glm::dot(delta, dir), 0., length);
        if (!(glm::length(delta - s * dir) < tol && s + tol >= previous)) {
            return false;
        }
        previous = s;
    }
    return true;
}

/**
 * @brief Concatenates two oriented clamped knot vectors and reconciles their homogeneous scales.
 * @param a First segment.
 * @param b Second segment.
 * @param reverseA Traverse the first segment backwards.
 * @param reverseB Traverse the second segment backwards.
 * @param tolerance Maximum displacement allowed during degree elevation.
 * @return Merged spline or no value for a collapsed or nonfinite knot interval.
 */
std::optional<Curve>
Append(const Curve& a, const Curve& b, bool reverseA, bool reverseB, double tolerance) {
    const auto          d = std::max(a.Space().Degree(), b.Space().Degree());
    std::vector<Pole>   p;
    std::vector<double> k;
    p.reserve(a.Controls().size() + b.Controls().size());
    k.reserve(p.capacity() + d + 1);
    const auto push = [&](const Curve& curve, bool reverse) {
        const auto raised = curve.Space().Degree() < d ? ElevateDegreeChecked(curve, d, tolerance)
                                                       : std::optional<Curve>{};
        if (!raised && curve.Space().Degree() != d) {
            return false;
        }
        const auto& segment = raised ? *raised : curve;
        const auto  poles   = segment.Controls();
        const auto  knots   = segment.Space().Knots();
        const bool  first   = p.empty();
        const auto  scale = first ? 1. : p.back().w / (reverse ? poles.back().w : poles.front().w);
        for (std::size_t j = first ? 0 : 1; j < poles.size(); ++j) {
            const auto h = scale * poles[reverse ? poles.size() - 1 - j : j];
            if (!(h.w > 0.)) {
                return false;
            }
            p.push_back(h);
        }
        const auto offset = first ? knots.front() : k.back();
        if (first) {
            k.assign(d + 1, offset);
        }
        double prior = reverse ? knots.back() : knots.front();
        for (std::size_t j = d + 1; j < knots.size() - 1; ++j) {
            const auto t     = knots[reverse ? knots.size() - 1 - j : j];
            const auto value = offset + (reverse ? knots.back() - t : t - knots.front());
            if (t != prior && !(value > k.back())) {
                return false;
            }
            k.push_back(value);
            prior = t;
        }
        return true;
    };
    if (!push(a, reverseA) || !push(b, reverseB)) {
        return {};
    }
    k.push_back(k.back());
    auto space = Basis::Adopt(d, std::move(k));
    if (!space) {
        return {};
    }
    return Curve::Adopt(std::move(*space), std::move(p));
}

/**
 * @brief Reads a piece control in traversal order.
 * @param pieces Borrowed planar polygons.
 * @param member Index and reverse flag.
 * @param j Oriented control number.
 * @return Planar control.
 */
UV Control(std::span<const BezierPolygon> pieces, Member member, unsigned j) noexcept {
    const auto& p = pieces[member.first];
    return p[member.second ? p.size() - 1 - j : j];
}

/**
 * @brief Forms the clamped chain using speed-matched knot widths before removing redundant copies.
 * @param pieces Input polygons.
 * @param order Optional traversal, empty for natural order.
 * @param tolerance Displacement budget including endpoint snaps.
 * @return Joined curve or no value for invalid or unrepresentable input.
 */
std::optional<CurveChange>
Assemble(std::span<const BezierPolygon> pieces, std::span<const Member> order, double tolerance) {
    if (pieces.empty() || !(tolerance >= 0. && std::isfinite(tolerance))) {
        return {};
    }
    const auto count  = order.empty() ? pieces.size() : order.size();
    const auto member = [&](std::size_t i) { return order.empty() ? Member{i, false} : order[i]; };
    const auto n      = pieces[member(0).first].size();
    if (n < 2 || n > 17 || count > ((1u << 18) - n - 1) / (n - 1)) {
        return {};
    }
    const auto          d = unsigned(n - 1);
    std::vector<double> widths(count, 0.);
    double              snap = 0., largest = 0., prior = 0.;
    for (std::size_t i = 0; i < count; ++i) {
        const auto m = member(i);
        if (pieces[m.first].size() != n) {
            return {};
        }
        for (const auto p : pieces[m.first]) {
            if (!std::isfinite(p.x) || !std::isfinite(p.y)) {
                return {};
            }
        }
        const auto start = Control(pieces, m, 0), end = Control(pieces, m, d);
        if (i) {
            const auto gap = Control(pieces, member(i - 1), d) - start;
            snap           = std::max(snap, std::hypot(gap.x, gap.y));
            if (snap > tolerance) {
                return {};
            }
            const auto v      = Control(pieces, m, 1) - start;
            const auto length = std::hypot(v.x, v.y);
            widths[i]         = widths[i - 1];
            if (length > 0. && prior > 0.) {
                widths[i] += std::log(length) - std::log(prior);
            }
            largest = std::max(largest, widths[i]);
        }
        const auto tangent = end - Control(pieces, m, d - 1);
        prior              = std::hypot(tangent.x, tangent.y);
    }
    double total = 0.;
    for (auto& v : widths) {
        v = std::exp(v - largest);
        total += v;
    }
    std::vector<double> knots(d + 1, 0.);
    std::vector<Pole>   poles;
    poles.reserve(count * d + 1);
    knots.reserve(count * d + d + 2);
    double sum = 0.;
    for (std::size_t i = 0; i < count; ++i) {
        sum += widths[i];
        const auto end = sum / total;
        if (!(end > knots.back())) {
            return {};
        }
        knots.insert(knots.end(), d, end);
        for (unsigned j = i ? 1 : 0; j <= d; ++j) {
            poles.emplace_back(Control(pieces, member(i), j), 0., 1.);
        }
    }
    knots.push_back(1.);
    auto space = Basis::Adopt(d, std::move(knots));
    if (!space) {
        return {};
    }
    const auto joined = Curve::Adopt(std::move(*space), std::move(poles));
    if (!joined) {
        return {};
    }
    auto out = WithoutSmoothJoints(*joined, tolerance - snap);
    if (out) {
        out->bound_ += snap;
    }
    return out;
}

/**
 * @brief Reads the outward end direction past repeated endpoint poles.
 * @param p Ordered polygon.
 * @param end True for the final endpoint.
 * @return Point and unit direction or no value for a singular end.
 */
std::optional<std::pair<UV, UV>> Direction(const BezierPolygon& p, bool end) noexcept {
    if (p.empty()) {
        return {};
    }
    const auto a = end ? p.back() : p.front();
    for (std::size_t i = 1; i < p.size(); ++i) {
        const auto v = a - p[end ? p.size() - 1 - i : i];
        if (v != UV(0.)) {
            const auto len = std::hypot(v.x, v.y);
            if (!(len > 0. && std::isfinite(len))) {
                return {};
            }
            return std::pair{a, v / len};
        }
    }
    return {};
}
}

/**
 * @brief Joins either end of two spatial splines while preserving the first input direction.
 * @param a First input spline.
 * @param b Second input spline.
 * @param tolerance Positive maximum distance between meeting endpoints.
 * @return Merged spline or no value when neither orientation is compatible.
 */
std::optional<Curve> JoinCurves(const Curve& a, const Curve& b, double tolerance) {
    if (!(tolerance > 0. && std::isfinite(tolerance)) || !CanJoin(a) || !CanJoin(b)) {
        return {};
    }
    for (bool aEnd : {true, false}) {
        for (bool bEnd : {false, true}) {
            const auto here = At(a, aEnd), there = At(b, bEnd);
            const auto gap = glm::distance(here, there);
            if (!(gap <= tolerance)) {
                continue;
            }
            const auto p = At(a, !aEnd), q = At(b, !bEnd);
            if (Straight(a, At(a, false), At(a, true), tolerance) &&
                Straight(b, At(b, false), At(b, true), tolerance)) {
                const auto length = glm::distance(p, q);
                if (std::isfinite(length) && length > 0.) {
                    const auto v    = (q - p) / length;
                    const auto near = [&](Point h) {
                        return glm::length(h - p - v * std::clamp(glm::dot(h - p, v), 0., length)) <
                               tolerance;
                    };
                    if (near(here) && near(there)) {
                        return aEnd ? Curve::LineChecked(p, q) : Curve::LineChecked(q, p);
                    }
                }
            }
            const auto last = aEnd ? here : there;
            if (gap <=
                .001 * (1. + std::max({std::abs(last.x), std::abs(last.y), std::abs(last.z)}))) {
                auto joined = aEnd ? Append(a, b, false, bEnd, tolerance)
                                   : Append(b, a, !bEnd, false, tolerance);
                if (joined) {
                    return joined;
                }
            }
        }
    }
    return {};
}

/**
 * @brief Joins ordered planar Bezier pieces with knot widths proportional to endpoint speeds.
 * @param pieces Connected polygons of one degree.
 * @param tolerance Maximum displacement at corresponding parameters.
 * @return Joined spline and displacement bound or no value on incompatible input.
 */
std::optional<CurveChange> JoinBezierPieces(
    std::span<const BezierPolygon> pieces,
    double                         tolerance) {
    return Assemble(pieces, {}, tolerance);
}

/**
 * @brief Orders loose pieces into smooth chains and joins each one independently.
 * @param pieces Unordered planar Bezier polygons.
 * @param tolerance Endpoint matching and reconstruction tolerance.
 * @return Every input exactly once with traversal senses and optional joined curves.
 */
std::vector<BezierChain> JoinBezierChains(std::span<const BezierPolygon> pieces, double tolerance) {
    using Endpoint = std::optional<std::pair<UV, UV>>;
    std::vector<Endpoint> ends;
    ends.reserve(2 * pieces.size());
    std::array<std::vector<std::size_t>, 2> sorted;
    for (const auto& piece : pieces) {
        for (bool side : {false, true}) {
            if (ends.emplace_back(Direction(piece, side))) {
                sorted[0].push_back(ends.size() - 1);
            }
        }
    }
    sorted[1] = sorted[0];
    for (int axis = 0; axis < 2; ++axis) {
        std::ranges::sort(sorted[axis], {}, [&](auto i) { return ends[i]->first[axis]; });
    }
    std::vector<bool> used(pieces.size(), false);
    const auto        find = [&](Member m, bool back) -> std::optional<Member> {
        const auto& here = ends[2 * m.first + (m.second != back)];
        if (!here || !(tolerance >= 0. && std::isfinite(tolerance))) {
            return {};
        }
        const auto window = [&](int axis) {
            const auto x     = here->first[axis];
            const auto value = [&](std::size_t i) { return ends[i]->first[axis]; };
            const auto lo = std::nextafter(x - tolerance, -std::numeric_limits<double>::infinity());
            const auto hi = std::nextafter(x + tolerance, std::numeric_limits<double>::infinity());
            return std::span(
                std::ranges::lower_bound(sorted[axis], lo, {}, value),
                std::ranges::upper_bound(sorted[axis], hi, {}, value));
        };
        const auto x = window(0), y = window(1);
        auto       best = ends.size();
        for (const auto id : x.size() <= y.size() ? x : y) {
            if (id >= best || used[id / 2]) {
                continue;
            }
            const auto& other = *ends[id];
            const auto  delta = here->first - other.first;
            if (glm::dot(here->second, other.second) <= -(1. - 5.e-13) &&
                std::hypot(delta.x, delta.y) <= tolerance) {
                best = id;
            }
        }
        if (best == ends.size()) {
            return {};
        }
        return Member{best / 2, bool(best % 2) == back};
    };
    std::vector<BezierChain> result;
    for (std::size_t i = 0; i < pieces.size(); ++i) {
        if (used[i]) {
            continue;
        }
        std::deque<Member> order{
            {i, false}
        };
        used[i] = true;
        for (bool back : {true, false}) {
            while (auto next = find(back ? order.back() : order.front(), back)) {
                used[next->first] = true;
                if (back) {
                    order.push_back(*next);
                } else {
                    order.push_front(*next);
                }
            }
        }
        auto& chain = result.emplace_back();
        chain.pieces_.assign(order.begin(), order.end());
        chain.joined_ = Assemble(pieces, chain.pieces_, tolerance);
    }
    return result;
}

}
