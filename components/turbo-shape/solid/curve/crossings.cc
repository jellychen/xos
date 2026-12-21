/**
 * @file crossings.cc
 * @brief Finds spatial and projected intersections of bounded rational splines.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#include "crossings.h"

#include "solid/datum/points.h"
#include "solid/nurbs/bezier-span.h"
#include "solid/nurbs/homogeneous.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
#include <numeric>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid {

namespace {

using Point = glm::dvec3;
using Pair  = glm::dvec2;

/**
 * @brief Removes the viewing component of a displacement.
 * @param v Spatial displacement.
 * @param axis Unit view direction or zero for space.
 * @return Displacement in the common metric.
 */
Point Flat(Point v, Point axis) noexcept {
    return v - axis * glm::dot(axis, v);
}

/**
 * @brief Carries a restricted positive-weight Bezier span in the query metric.
 */
struct Piece {
    /**
     * @brief Homogeneous poles after translation and optional projection.
     */
    std::array<glm::dvec4, 17> net_{};
    /**
     * @brief Actual degree and native interval.
     */
    unsigned degree_{};
    Pair     range_{};
    /**
     * @brief Hull box and maximal distance of the polygon to its oriented segment.
     */
    Point  lo_{}, hi_{};
    double error_{};

    /**
     * @brief Reads one Euclidean control.
     * @param i Pole index.
     * @return Cartesian projected position.
     */
    Point At(unsigned i) const noexcept {
        return Point(net_[i]) / net_[i].w;
    }

    /**
     * @brief Updates the box and chord error, guarding against backtracking on a straight line.
     * @return True for representable, positive-weight data.
     */
    bool Measure() noexcept {
        const auto start = At(0), chord = At(degree_) - start;
        const auto square = glm::dot(chord, chord);
        if (!std::isfinite(square)) {
            return false;
        }
        lo_ = hi_       = start;
        error_          = 0.;
        double previous = 0.;
        for (unsigned i = 0; i <= degree_; ++i) {
            const auto p = At(i);
            if (!Detail::Finite(p)) {
                return false;
            }
            lo_ = glm::min(lo_, p);
            hi_ = glm::max(hi_, p);
            const auto parameter =
                square > 0. ? std::clamp(glm::dot(p - start, chord) / square, previous, 1.) : 0.;
            const double gap = glm::length(p - start - parameter * chord);
            if (!std::isfinite(gap)) {
                return false;
            }
            error_   = std::max(error_, gap);
            previous = parameter;
        }
        return true;
    }

    /**
     * @brief Splits this piece without creating new spline knot vectors.
     * @param left Receives lower half.
     * @param right Receives upper half.
     * @return True when the midpoint and both hulls are valid.
     */
    bool Divide(Piece& left, Piece& right) const noexcept {
        const auto middle = std::midpoint(range_.x, range_.y);
        if (!(range_.x < middle && middle < range_.y)) {
            return false;
        }
        left.range_  = {range_.x, middle};
        right.range_ = {middle, range_.y};
        left.degree_ = right.degree_ = degree_;
        auto tmp                     = net_;
        left.net_[0]                 = tmp[0];
        right.net_[degree_]          = tmp[degree_];
        for (unsigned i = 1; i <= degree_; ++i) {
            for (unsigned j = 0; j <= degree_ - i; ++j) {
                tmp[j] = .5 * tmp[j] + .5 * tmp[j + 1];
            }
            left.net_[i]            = tmp[0];
            right.net_[degree_ - i] = tmp[degree_ - i];
        }
        return left.Measure() && right.Measure();
    }

    /**
     * @brief Converts a chord fraction to a native initial guess, exactly for rational lines.
     * @param fraction Unit chord coordinate.
     * @return Native parameter.
     */
    double Parameter(double fraction) const noexcept {
        if (degree_ == 1) {
            const auto a = fraction * net_[0].w, b = (1. - fraction) * net_[1].w;
            fraction = a / (a + b);
        }
        return std::lerp(range_.x, range_.y, fraction);
    }
};

/**
 * @brief Extracts projected polynomial pieces in native order.
 * @param curve Input spatial spline.
 * @param origin Shared local origin.
 * @param axis Unit viewing direction or zero.
 * @param pieces Receives positive-weight pieces with hull bounds.
 * @return False for a discontinuous spline or an invalid weight.
 */
bool Prepare(const Curve& curve, Point origin, Point axis, std::vector<Piece>& pieces) {
    const auto& space  = curve.Space();
    const auto  k      = space.Knots();
    const auto  degree = space.Degree();
    for (std::size_t i = degree; i < space.Count(); ++i) {
        if (k[i] == k[i + 1]) {
            continue;
        }
        if (k[i] > space.Range().x && k[i - degree] == k[i]) {
            return false;
        }
        auto& piece = pieces.emplace_back();
        std::copy_n(curve.Controls().begin() + (i - degree), degree + 1, piece.net_.begin());
        if (!Detail::BezierSpan(space, i, k[i], k[i + 1], piece.net_)) {
            return false;
        }
        piece.degree_ = degree;
        piece.range_  = {k[i], k[i + 1]};
        for (unsigned j = 0; j <= degree; ++j) {
            const auto h = piece.net_[j];
            if (!(h.w > 0.)) {
                return false;
            }
            piece.net_[j] = {Flat(Point(h) - origin * h.w, axis), h.w};
        }
        if (!piece.Measure()) {
            return false;
        }
    }
    return !pieces.empty();
}

/**
 * @brief Computes closest points of two finite chords, preferring the start of a parallel overlap.
 * @param a First start.
 * @param u First displacement.
 * @param b Second start.
 * @param v Second displacement.
 * @return Fractions in the closed unit square.
 */
Pair Chords(Point a, Point u, Point b, Point v) noexcept {
    const auto   r  = a - b;
    const double uu = glm::dot(u, u), vv = glm::dot(v, v), uv = glm::dot(u, v);
    const double ur = glm::dot(u, r), vr = glm::dot(v, r);
    if (!(vv > 0.)) {
        return {uu > 0. ? std::clamp(-ur / uu, 0., 1.) : 0., 0.};
    }
    const auto   n   = glm::cross(u, v);
    const double det = glm::dot(n, n);
    double       x =
        det > 1.e-28 * uu * vv ? std::clamp(glm::dot(glm::cross(v, r), n) / det, 0., 1.) : 0.;
    const double y = std::clamp((uv * x + vr) / vv, 0., 1.);
    if (uu > 0.) {
        x = std::clamp((uv * y - ur) / uu, 0., 1.);
    }
    return {x, y};
}

/**
 * @brief Recognizes two identical rational nets in either direction before subdividing.
 * @param a First piece.
 * @param b Second piece.
 * @param reverse Match the second piece in reverse.
 * @return True for matching projected controls and proportional weights.
 */
bool Same(const Piece& a, const Piece& b, bool reverse) noexcept {
    if (a.degree_ != b.degree_) {
        return false;
    }
    const double ratio = a.net_[0].w / b.net_[reverse ? b.degree_ : 0].w;
    for (unsigned i = 0; i <= a.degree_; ++i) {
        const unsigned j = reverse ? b.degree_ - i : i;
        if (a.net_[i] != b.net_[j] * ratio) {
            return false;
        }
    }
    return true;
}

/**
 * @brief Searches a pair of bounded spline spans with shared subdivision and refinement limits.
 */
class Intersections {
public:

    /**
     * @brief Borrows both curves while collecting native parameters.
     * @param a First spatial curve.
     * @param b Second spatial curve.
     * @param axis Projection direction or zero.
     * @param tolerance Allowed separation.
     */
    Intersections(const Curve& a, const Curve& b, Point axis, double tolerance)
        : a_(a), b_(b), axis_(axis), tolerance_(tolerance) {
    }

    /**
     * @brief Resolves one pair of Bezier spans and prunes separated hulls.
     * @param a First subinterval.
     * @param b Second subinterval.
     * @param depth Current number of subdivisions.
     * @return True on a resolved miss, overlap or hit.
     */
    bool Visit(const Piece& a, const Piece& b, unsigned depth = 0) {
        if (!work_ || depth > 96) {
            return false;
        }
        --work_;
        for (int i = 0; i < 3; ++i) {
            if (a.hi_[i] + tolerance_ < b.lo_[i] || b.hi_[i] + tolerance_ < a.lo_[i]) {
                return true;
            }
        }
        if (!depth) {
            first_  = &a;
            second_ = &b;
            if (Same(a, b, false)) {
                return Add({a.range_.x, b.range_.x}, a.range_.y);
            }
            if (Same(a, b, true)) {
                return Add({a.range_.x, b.range_.y}, a.range_.y);
            }
        }
        const auto p = a.At(0), q = b.At(0), u = a.At(a.degree_) - p, v = b.At(b.degree_) - q;
        const auto fractions = Chords(p, u, q, v);
        const auto gap       = glm::length((p - q) + fractions.x * u - fractions.y * v);
        if (gap > tolerance_ + a.error_ + b.error_) {
            return true;
        }
        if (a.error_ + b.error_ <= .125 * tolerance_) {
            const Pair seed{a.Parameter(fractions.x), b.Parameter(fractions.y)};
            if (!depth && a.degree_ == 1 && b.degree_ == 1) {
                const auto square = glm::dot(u, u);
                if (square > 0. &&
                    glm::length(glm::cross(u, v)) <= 1.e-14 * glm::length(u) * glm::length(v)) {
                    const auto end = std::max(glm::dot(q - p, u), glm::dot(q + v - p, u)) / square;
                    return Add(seed, a.Parameter(std::clamp(end, 0., 1.)));
                }
                return Add(seed, seed.x);
            }
            return Refine(seed);
        }
        Piece left, right;
        if (a.error_ >= b.error_) {
            return a.Divide(left, right) && Visit(left, b, depth + 1) && Visit(right, b, depth + 1);
        }
        return b.Divide(left, right) && Visit(a, left, depth + 1) && Visit(a, right, depth + 1);
    }

    /**
     * @brief Merges shared seams and contiguous overlaps in first-curve order.
     * @return Distinct spatial point pairs.
     */
    std::vector<CurveCrossing> Finish() {
        std::ranges::sort(hits_, {}, [](const auto& h) { return h.first.parameters_.x; });
        std::vector<CurveCrossing> result;
        double                     covered = -std::numeric_limits<double>::infinity();
        for (const auto& [hit, stop] : hits_) {
            if (hit.parameters_.x <= covered) {
                covered = std::max(covered, stop);
                continue;
            }
            if (stop > hit.parameters_.x) {
                covered = stop;
            }
            if (std::ranges::none_of(result, [&](const auto& prior) {
                    return glm::length(Flat(prior.on_a_ - hit.on_a_, axis_)) <= tolerance_ &&
                           glm::length(Flat(prior.on_b_ - hit.on_b_, axis_)) <= tolerance_;
                })) {
                result.push_back(hit);
            }
        }
        return result;
    }

private:

    /**
     * @brief Keeps only candidates verified by evaluating the original curves.
     * @param t Pair of native parameters.
     * @param stop End of an overlap on the first curve, or its point parameter.
     * @return False if a curve cannot be evaluated.
     */
    bool Add(Pair t, double stop) {
        const auto a = a_.Point(t.x), b = b_.Point(t.y);
        if (!a || !b) {
            return false;
        }
        const auto distance = glm::length(Flat(*a - *b, axis_));
        if (!std::isfinite(distance)) {
            return false;
        }
        if (distance <= tolerance_) {
            hits_.emplace_back(CurveCrossing{t, *a, *b}, stop);
        }
        return true;
    }

    /**
     * @brief Evaluates a projected difference before division to retain small tangency residuals.
     * @param piece Unsplit Bezier span.
     * @param t Native parameter.
     * @param origin Nearby reference position.
     * @return Position relative to the reference and derivative in native units.
     */
    static std::pair<Point, Point> Local(const Piece& piece, double t, Point origin) {
        const auto   d     = piece.degree_;
        const double width = piece.range_.y - piece.range_.x, u = (t - piece.range_.x) / width;
        auto         net = piece.net_;
        for (unsigned j = 0; j <= d; ++j) {
            net[j] -= glm::dvec4(origin * net[j].w, 0.);
        }
        for (unsigned n = d; n > 1; --n) {
            for (unsigned j = 0; j < n; ++j) {
                net[j] = (1. - u) * net[j] + u * net[j + 1];
            }
        }
        const auto h = (1. - u) * net[0] + u * net[1], delta = net[1] - net[0];
        const auto p = Point(h) / h.w;
        return {p, (Point(delta) - delta.w * p) * (double(d) / width / h.w)};
    }

    /**
     * @brief Corrects a chord estimate by minimizing the residual in the two tangent directions.
     * @param t Initial native parameters.
     * @return False on evaluation failure.
     */
    bool Refine(Pair t) {
        const Pair lo(first_->range_.x, second_->range_.x), hi(first_->range_.y, second_->range_.y);
        double     best   = std::numeric_limits<double>::infinity();
        Pair       winner = t;
        for (unsigned step = 0; step < 48; ++step) {
            const auto [p, v] = Local(*second_, t.y, Point(0.));
            const auto [r, u] = Local(*first_, t.x, p);
            const double norm = glm::length(r);
            if (!std::isfinite(norm) || !Detail::Finite(u) || !Detail::Finite(v)) {
                return false;
            }
            if (norm >= best) {
                break;
            }
            best   = norm;
            winner = t;
            if (norm == 0.) {
                break;
            }
            const auto   n  = glm::cross(u, v);
            const double uu = glm::dot(u, u), vv = glm::dot(v, v), det = glm::dot(n, n);
            Pair         delta(0.);
            if (det > 1.e-28 * uu * vv) {
                delta = {glm::dot(glm::cross(v, r), n) / det, glm::dot(glm::cross(u, r), n) / det};
            } else if (uu >= vv && uu > 0.) {
                delta.x = -glm::dot(r, u) / uu;
            } else if (vv > 0.) {
                delta.y = glm::dot(r, v) / vv;
            }
            auto next = glm::clamp(t + delta, lo, hi);
            if (next.x != t.x + delta.x && vv > 0.) {
                next.y = std::clamp(t.y + glm::dot(r + (next.x - t.x) * u, v) / vv, lo.y, hi.y);
            }
            if (next.y != t.y + delta.y && uu > 0.) {
                next.x = std::clamp(t.x - glm::dot(r - (next.y - t.y) * v, u) / uu, lo.x, hi.x);
            }
            if (t == next) {
                break;
            }
            t = next;
        }
        return Add(winner, winner.x);
    }

    /**
     * @brief Original curves and shared separation metric.
     */
    const Curve& a_;
    const Curve& b_;
    Point        axis_;
    double       tolerance_;
    /**
     * @brief Original span limits, candidate list and total pair budget.
     */
    const Piece*                                  first_  = nullptr;
    const Piece*                                  second_ = nullptr;
    std::vector<std::pair<CurveCrossing, double>> hits_;
    std::size_t                                   work_ = 1u << 20;
};
}

/**
 * @brief Intersects positive-weight splines in space or in orthographic projection.
 * @param a First continuous spline, defining output order.
 * @param b Second continuous spline.
 * @param along View direction, omitted for spatial intersection.
 * @param tolerance Positive distance threshold in model units.
 * @return Ordered crossings or no value on invalid data or exhausted subdivision work.
 */
std::optional<std::vector<CurveCrossing>>
Crossings(const Curve& a, const Curve& b, std::optional<glm::dvec3> along, double tolerance) {
    if (!(tolerance > 0. && std::isfinite(tolerance))) {
        return {};
    }
    Point axis(0.);
    if (along) {
        const auto n = UnitDirection(*along);
        if (!n) {
            return {};
        }
        axis = *n;
    }
    const auto origin = a.Point(a.Space().Range().x);
    if (!origin) {
        return {};
    }
    std::vector<Piece> first, second;
    if (!Prepare(a, *origin, axis, first) || !Prepare(b, *origin, axis, second)) {
        return {};
    }
    Intersections search(a, b, axis, tolerance);
    if (first.size() == 1 && second.size() == 1) {
        if (!search.Visit(first.front(), second.front())) {
            return {};
        }
        return search.Finish();
    }

    /*
     * Sweep the longest box dimension and maintain just the opposing
     * spans that can still overlap. No all-pairs list is materialized.
     */
    Point lo = first.front().lo_, hi = first.front().hi_;
    for (const auto* set : {&first, &second}) {
        for (const auto& item : *set) {
            lo = glm::min(lo, item.lo_);
            hi = glm::max(hi, item.hi_);
        }
    }
    const auto size = hi - lo;
    const int  dim  = size.x >= size.y && size.x >= size.z ? 0 : size.y >= size.z ? 1 : 2;
    const auto key  = [&](const Piece& p) { return p.lo_[dim]; };
    std::ranges::sort(first, {}, key);
    std::ranges::sort(second, {}, key);
    std::array<std::multimap<double, const Piece*>, 2> active;
    std::size_t                                        i = 0, j = 0;
    while (i < first.size() || j < second.size()) {
        const bool useA =
            j == second.size() || (i < first.size() && key(first[i]) <= key(second[j]));
        const auto& p     = useA ? first[i++] : second[j++];
        auto&       other = active[!useA];
        other.erase(other.begin(), other.lower_bound(key(p) - tolerance));
        for (const auto& entry : other) {
            const auto& q = *entry.second;
            if (!(useA ? search.Visit(p, q) : search.Visit(q, p))) {
                return {};
            }
        }
        active[useA].emplace(p.hi_[dim], &p);
    }
    return search.Finish();
}

}
