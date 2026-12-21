/**
 * @file planar-query.cc
 * @brief Evaluates planar control bounds, identity witnesses and nearest spline samples.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#include "planar-query.h"

#include "closest.h"
#include "fit.h"
#include "solid/nurbs/bezier-span.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numeric>
#include <vector>
#include <glm/common.hpp>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid {

/**
 * @brief Bounds distance to a convex-hull segment by its control box.
 * @param controls Control points of a line, Bezier or positive-weight conic.
 * @param point Query in the same plane.
 * @return Squared lower bound, zero for an empty span.
 */
double ControlBoxDistanceSquared(std::span<const glm::dvec2> controls, glm::dvec2 point) noexcept {
    if (controls.empty()) {
        return 0.;
    }
    auto lo = controls.front(), hi = lo;
    for (auto p : controls) {
        lo = glm::min(lo, p);
        hi = glm::max(hi, p);
    }
    const auto d = point - glm::clamp(point, lo, hi);
    return glm::dot(d, d);
}

/**
 * @brief Checks that each displaced point still has a unique identity in the same order.
 * @param original Original ordered sketch points.
 * @param moved Updated points in matching order.
 * @param within Positive relative motion allowance.
 * @param work Maximum candidates examined, including each expected match.
 * @return Empty on invalid inputs, false on ambiguity or exhausted candidate allowance.
 */
std::optional<bool> OrderedNearbyPoints(
    std::span<const glm::dvec2> original,
    std::span<const glm::dvec2> moved,
    double                      within,
    std::size_t                 work) {
    const auto valid = [](glm::dvec2 p) { return std::isfinite(p.x) && std::isfinite(p.y); };
    if (original.size() != moved.size() || original.size() > 20000 ||
        !(within > 0. && std::isfinite(within)) || !std::ranges::all_of(original, valid) ||
        !std::ranges::all_of(moved, valid)) {
        return {};
    }
    std::array<std::vector<std::size_t>, 2> order;
    for (int axis = 0; axis < 2; ++axis) {
        auto& ids = order[axis];
        ids.resize(moved.size());
        std::iota(ids.begin(), ids.end(), std::size_t(0));
        std::ranges::sort(ids, [&](auto a, auto b) {
            return moved[a][axis] == moved[b][axis] ? a < b : moved[a][axis] < moved[b][axis];
        });
    }
    for (std::size_t i = 0; i < original.size(); ++i) {
        const auto   a = original[i], b = moved[i];
        const double displacement = std::hypot(a.x - b.x, a.y - b.y), radius = 2. * displacement;
        const auto allowance = within * (1. + std::max(std::hypot(a.x, a.y), std::hypot(b.x, b.y)));
        if (!(displacement <= allowance && std::isfinite(allowance)) || !valid(a - radius) ||
            !valid(a + radius)) {
            return false;
        }
        const auto candidates = [&](int axis) {
            const auto& ids     = order[axis];
            const auto  project = [&](auto index) { return moved[index][axis]; };
            return std::span(
                std::ranges::lower_bound(ids, a[axis] - radius, {}, project),
                std::ranges::upper_bound(ids, a[axis] + radius, {}, project));
        };
        const auto x = candidates(0), y = candidates(1);
        const auto nearest = x.size() <= y.size() ? x : y;
        if (nearest.size() > work) {
            return false;
        }
        work -= nearest.size();
        for (auto j : nearest) {
            if (i == j) {
                continue;
            }
            const auto d     = moved[j] - a;
            const auto other = std::hypot(d.x, d.y);
            if (!std::isfinite(other) || displacement >= .75 * other) {
                return false;
            }
        }
    }
    return true;
}

namespace {

using Point = glm::dvec2;
using Net   = std::array<Point, 10>;

/**
 * @brief Records the point and native parameter without re-evaluating a spline.
 * @param p Evaluated planar point.
 * @param query Planar target.
 * @param t Native parameter.
 * @param visit Candidate receiver.
 * @return True for a finite distance.
 */
bool Consider(Point p, Point query, double t, const auto& visit) {
    const auto distance = glm::length(p - query);
    if (!std::isfinite(distance)) {
        return false;
    }
    visit(CurvePoint{
        {p, 0.},
        t, distance
    });
    return true;
}

/**
 * @brief Refines a convex squared distance using derivatives from the last two de Casteljau rows.
 * @param net Restricted Bezier polygon.
 * @param d Degree.
 * @param query Planar target.
 * @param a Lower native parameter.
 * @param b Upper native parameter.
 * @param visit Candidate receiver.
 * @return False on numerical failure.
 */
bool Refine(const Net& net, unsigned d, Point query, double a, double b, const auto& visit) {
    if (glm::dot(net[0] - query, net[1] - net[0]) >= 0.) {
        return Consider(net[0], query, a, visit);
    }
    if (glm::dot(net[d] - query, net[d] - net[d - 1]) <= 0.) {
        return Consider(net[d], query, b, visit);
    }
    if (d == 1) {
        const auto v = net[1] - net[0];
        const auto u = std::clamp(glm::dot(query - net[0], v) / glm::dot(v, v), 0., 1.);
        return Consider(net[0] + u * v, query, std::lerp(a, b, u), visit);
    }
    double lo = 0., hi = 1., u = .5;
    for (unsigned step = 0; step < 48; ++step) {
        auto       row   = net;
        const auto blend = [u](Point x, Point y) { return (1. - u) * x + u * y; };
        for (unsigned n = d; n > 2; --n) {
            for (unsigned j = 0; j < n; ++j) {
                row[j] = blend(row[j], row[j + 1]);
            }
        }
        const auto l = blend(row[0], row[1]), r = blend(row[1], row[2]);
        const auto p = blend(l, r), v = double(d) * (r - l);
        const auto acc = double(d * (d - 1)) * ((row[2] - row[1]) - (row[1] - row[0]));
        const auto f = glm::dot(p - query, v), slope = glm::dot(v, v) + glm::dot(p - query, acc);
        if (f == 0. || step == 47) {
            return Consider(p, query, std::lerp(a, b, u), visit);
        }
        if (f < 0.) {
            lo = u;
        } else {
            hi = u;
        }
        auto next = slope > 0. ? u - f / slope : std::midpoint(lo, hi);
        if (!(next >= lo && next <= hi)) {
            next = std::midpoint(lo, hi);
        }
        if (std::abs(next - u) <= 1.e-14) {
            return Consider(p, query, std::lerp(a, b, u), visit);
        }
        u = next;
    }
    return false;
}

/**
 * @brief Separates monotone, convex and ambiguous squared distances using derivative control hulls.
 * @param d Polynomial degree.
 * @param net Restricted control polygon.
 * @param query Planar target.
 * @param a Lower native parameter.
 * @param b Upper native parameter.
 * @param best Running nearest witness.
 * @param visit Candidate receiver including ties.
 * @param work Remaining nodes for this span.
 * @param depth Number of midpoint subdivisions.
 * @return False for unresolved work or nonfinite data.
 */
bool Inspect(
    unsigned          d,
    Net               net,
    Point             query,
    double            a,
    double            b,
    const CurvePoint& best,
    const auto&       visit,
    unsigned&         work,
    unsigned          depth = 0) {
    if (!work) {
        return false;
    }
    --work;
    const auto bound = best.distance_ + 1.e-4 * (1. + best.distance_);
    const auto box   = [&](const Net& p) {
        return ControlBoxDistanceSquared(std::span(p).first(d + 1), glm::dvec2(query));
    };
    if (box(net) > bound * bound) {
        return true;
    }

    Net    tangent{};
    double lo = std::numeric_limits<double>::infinity(), hi = -lo;
    for (unsigned j = 0; j < d; ++j) {
        tangent[j] = double(d) * (net[j + 1] - net[j]);
        for (unsigned i = 0; i <= d; ++i) {
            const auto value = glm::dot(net[i] - glm::dvec2(query), tangent[j]);
            lo               = std::min(lo, value);
            hi               = std::max(hi, value);
        }
    }
    if (lo > 0. || hi < 0. || (lo == 0. && hi == 0.)) {
        return Consider(net[hi < 0. ? d : 0], query, hi < 0. ? b : a, visit);
    }

    /*
     * Bound the derivative of (C-Q) dot C' from below. Positive
     * curvature of squared distance permits a single bracketed solve.
     */
    double speed = std::numeric_limits<double>::infinity(), bend = d == 1 ? 0. : speed;
    for (unsigned i = 0; i < d; ++i) {
        for (unsigned j = i; j < d; ++j) {
            speed = std::min(speed, glm::dot(tangent[i], tangent[j]));
        }
        if (i + 1 < d) {
            const auto acceleration = double(d - 1) * (tangent[i + 1] - tangent[i]);
            for (unsigned j = 0; j <= d; ++j) {
                bend = std::min(bend, glm::dot(net[j] - glm::dvec2(query), acceleration));
            }
        }
    }
    if (speed + bend > 0.) {
        return Refine(net, d, query, a, b, visit);
    }
    const auto mid = std::midpoint(a, b);
    if (depth == 24 || mid == a || mid == b) {
        return Refine(net, d, query, a, b, visit) && Consider(net[0], query, a, visit) &&
               Consider(net[d], query, b, visit);
    }

    Net left{}, right{};
    left[0]  = net[0];
    right[d] = net[d];
    for (unsigned k = 1; k <= d; ++k) {
        for (unsigned j = 0; j <= d - k; ++j) {
            net[j] = .5 * net[j] + .5 * net[j + 1];
        }
        left[k]      = net[0];
        right[d - k] = net[d - k];
    }
    const auto lower = [&] {
        return Inspect(d, left, query, a, mid, best, visit, work, depth + 1);
    };
    const auto upper = [&] {
        return Inspect(d, right, query, mid, b, best, visit, work, depth + 1);
    };
    return box(left) <= box(right) ? lower() && upper() : upper() && lower();
}
}

/**
 * @brief Finds the signed distance, active controls and gradient eligibility of a planar B-spline.
 * @param controls Borrowed Cartesian control polygon.
 * @param degree Requested degree, at most nine for explicit and periodic curves.
 * @param point Finite query in sketch coordinates.
 * @param periodic Wrap uniform controls across the seam.
 * @param knots Explicit clamped knots or empty for a uniform spline.
 * @param weights Empty or constant positive weights on an explicit curve.
 * @return Nearest sample and derivative data, or no value for invalid or unresolved input.
 */
std::optional<PlanarClosest> BSplineClosest(
    std::span<const glm::dvec2> controls,
    unsigned                    degree,
    glm::dvec2                  point,
    bool                        periodic,
    std::span<const double>     knots,
    std::span<const double>     weights) {
    const auto count = controls.size();
    if (count < 2 || count > 16384 || !std::isfinite(point.x) || !std::isfinite(point.y)) {
        return {};
    }
    std::optional<Basis> space;
    if (!knots.empty()) {
        if (periodic || !CheckControl(count, degree, knots, weights) ||
            std::ranges::any_of(weights, [&](double w) { return w != weights.front(); })) {
            return {};
        }
        space = Basis::Create(degree, knots);
    } else if (!weights.empty()) {
        return {};
    } else if (periodic) {
        if (!degree || degree > 9 || count <= degree) {
            return {};
        }
        std::vector<double> uniform(count + 2 * degree + 1);
        std::iota(uniform.begin(), uniform.end(), 0.);
        space = Basis::Adopt(degree, std::move(uniform));
    } else {
        degree = std::clamp(degree, 1u, std::min(9u, unsigned(count - 1)));
        space  = Basis::Uniform(degree, count);
    }
    if (!space) {
        return {};
    }
    const auto k = space->Knots();
    for (auto p : controls) {
        if (!std::isfinite(p.x) || !std::isfinite(p.y)) {
            return {};
        }
    }
    std::vector<std::pair<double, std::size_t>> spans;
    spans.reserve(space->Count() - degree);
    for (std::size_t i = degree; i < space->Count(); ++i) {
        if (k[i] >= k[i + 1]) {
            continue;
        }
        std::array<glm::dvec2, 10> net;
        for (unsigned j = 0; j <= degree; ++j) {
            net[j] = controls[(i - degree + j) % count];
        }
        spans.emplace_back(ControlBoxDistanceSquared(std::span(net).first(degree + 1), point), i);
    }
    std::ranges::sort(spans);
    const auto  range  = space->Range();
    const auto  period = range.y - range.x;
    CurvePoint  best{{}, 0., std::numeric_limits<double>::infinity()};
    std::size_t winner = 0;
    bool        tied   = false;
    for (const auto& [bound, i] : spans) {
        const auto guard = best.distance_ + 1.e-4 * (1. + best.distance_);
        if (bound > guard * guard) {
            break;
        }
        const auto visit = [&](const CurvePoint& p) {
            const auto band         = 1.e-5 * (1. + std::min(best.distance_, p.distance_)),
                       epsilon      = 1.e-12 * (1. + p.distance_);
            const double separation = std::abs(p.parameter_ - best.parameter_);
            const double gap =
                periodic ? std::min(separation, std::abs(period - separation)) : separation;
            if (gap > 1.e-4 * period && std::abs(p.distance_ - best.distance_) <= band &&
                glm::distance(p.point_, best.point_) > band) {
                tied = true;
            }
            if (p.distance_ + epsilon < best.distance_ ||
                (std::abs(p.distance_ - best.distance_) <= epsilon &&
                 p.parameter_ < best.parameter_)) {
                if (p.distance_ + band < best.distance_) {
                    tied = false;
                }
                best   = p;
                winner = i;
            }
        };
        Net polygon{};
        for (unsigned j = 0; j <= degree; ++j) {
            polygon[j] = controls[(i - degree + j) % count];
        }
        unsigned work = 8192;
        if (!Detail::BezierSpan(*space, i, k[i], k[i + 1], polygon) ||
            !Consider(polygon[0], point, k[i], visit) ||
            !Consider(polygon[degree], point, k[i + 1], visit) ||
            !Inspect(degree, polygon, point, k[i], k[i + 1], best, visit, work)) {
            return {};
        }
    }
    if (!winner) {
        return {};
    }
    const auto t      = best.parameter_;
    const auto values = space->Evaluate(t, 1, t == k[winner + 1]);
    if (!values || values->first_ != winner - degree) {
        return {};
    }
    PlanarClosest result{};
    result.parameter_ = t;
    result.degree_    = degree;
    glm::dvec2 tangent(0.);
    for (unsigned i = 0; i <= degree; ++i) {
        const auto index   = (winner - degree + i) % count;
        result.indices_[i] = index;
        result.basis_[i]   = values->rows_[0][i];
        result.point_ += controls[index] * result.basis_[i];
        tangent += controls[index] * values->rows_[1][i];
    }
    const auto   delta = point - result.point_;
    const double speed = glm::length(tangent), distance = glm::length(delta);
    if (!std::isfinite(speed) || !std::isfinite(distance)) {
        return {};
    }
    result.signed_distance_ = tangent.x * delta.y >= tangent.y * delta.x ? distance : -distance;
    if (speed > 1.e-12) {
        result.normal_ = glm::dvec2(-tangent.y, tangent.x) / speed;
    }
    const auto slack = 1.e-7 * (k[winner + 1] - k[winner]);
    const bool corner =
        (t - k[winner] <= slack && k[winner] - k[winner - degree + 1] <= 1.e-12) ||
        (k[winner + 1] - t <= slack && k[winner + degree] - k[winner + 1] <= 1.e-12);
    const bool interior = periodic || std::min(t - range.x, range.y - t) > 1.e-7 * period;
    result.analytic_gradient_ =
        interior && !corner && !tied && speed > 1.e-12 &&
        std::abs(glm::dot(delta, tangent)) <= 1.e-6 * speed * (1. + distance);
    return result;
}
}
