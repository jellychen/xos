/**
 * @file dxf-ellipse.cc
 * @brief Recognizes full ellipses from directed rational quadratic loops.
 * @details C++20 adaptation of SolidCore path conversion. See solid/NOTICE.
 */

#include "dxf-conversion.h"

#include "solid/curve/drawing-angle.h"
#include "solid/curve/ellipse-number.h"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid::Detail {

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

namespace {
using Point = glm::dvec2;
using N     = EllipseNumber;
using Path  = std::span<const SketchSegment>;

/**
 * @brief Two-coordinate expansions for local closure and support tests.
 */
struct Pair {
    /**
     * @brief Cartesian components with independent error bounds.
     */
    N x_, y_;

    /**
     * @brief Lifts a stored point.
     * @param p Source coordinates.
     * @return Exact expansions.
     */
    static Pair Exact(Point p) noexcept {
        return {{p.x}, {p.y}};
    }

    /**
     * @brief Adds two local vectors.
     * @param p Other vector.
     * @return Bounded sum.
     */
    Pair operator+(const Pair& p) const noexcept {
        return {x_ + p.x_, y_ + p.y_};
    }

    /**
     * @brief Subtracts two local vectors.
     * @param p Other vector.
     * @return Bounded difference.
     */
    Pair operator-(const Pair& p) const noexcept {
        return {x_ - p.x_, y_ - p.y_};
    }

    /**
     * @brief Multiplies both coordinates.
     * @param k Exact scale.
     * @return Scaled vector.
     */
    Pair operator*(double k) const noexcept {
        return {x_ * N{k}, y_ * N{k}};
    }

    /**
     * @brief Divides by a positive scale.
     * @param k Normalizing value.
     * @return Normalized vector.
     */
    Pair operator/(const N& k) const noexcept {
        return {x_ / k, y_ / k};
    }

    /**
     * @brief Determines the local orientation.
     * @param p Second ray.
     * @return Signed unit, zero, or two when uncertain.
     */
    int Orientation(const Pair& p) const noexcept {
        return (x_ * p.y_ - y_ * p.x_).Sign();
    }

    /**
     * @brief Checks both component tolerances.
     * @param limit Local resolution.
     * @return True if both residuals fit.
     */
    bool Fits(Point limit) const noexcept {
        return x_.Fits(limit.x) && y_.Fits(limit.y);
    }

    /**
     * @brief Combines both terms at storage precision.
     * @return Rounded coordinates.
     */
    Point Rounded() const noexcept {
        return {x_.high_ + x_.low_, y_.high_ + y_.low_};
    }
};

/**
 * @brief Computes a local half-ulp independently of world translation.
 * @param low Minimum ordinate.
 * @param high Maximum ordinate.
 * @return Resolution or an invalid sentinel.
 */
double Resolution(double low, double high) noexcept {
    const auto   half  = (N{high} - N{low}).Half();
    const double lower = half.Lower(), gap = N::Up(lower) - lower;
    return half.Sign() == 1 && gap * .5 > 0. && gap * .5 * 2. == gap ? gap * .5 : NAN;
}

/**
 * @brief Returns componentwise error radii.
 * @param p Rounded point.
 * @return Rounding cell radii.
 */
Point Radius(Point p) noexcept {
    return {N::Radius(p.x), N::Radius(p.y)};
}

/**
 * @brief Adds componentwise error bounds.
 * @param a First budget.
 * @param b Second budget.
 * @return Upper sum.
 */
Point Add(Point a, Point b) noexcept {
    return {N::Add(a.x, b.x), N::Add(a.y, b.y)};
}

/**
 * @brief Extracts an admitted rational quadratic.
 * @param path All-conic loop.
 * @param i Valid index.
 * @return Borrowed piece.
 */
const ConicSegment& At(Path path, std::size_t i) noexcept {
    return std::get<ConicSegment>(path[i]);
}

/**
 * @brief Verifies opposite corners, tangent controls and projected error of four quarter arcs.
 * @param path Exactly four consecutive quarter conics.
 * @param local Resolution of the local span.
 * @return Whole ellipse or no match.
 */
std::optional<EllipseArc> Quarters(Path path, Point local) noexcept {
    Pair                sum{};
    std::array<Pair, 4> corners;
    Point               cell{}, controls{}, sums{};
    for (unsigned i = 0; i < 4; ++i) {
        const auto& q = At(path, i);
        corners[i]    = Pair::Exact(q.start_);
        sum           = sum + corners[i] * .25;
        cell          = glm::max(cell, Radius(q.start_));
        controls      = glm::max(controls, Radius(q.apex_));
        sums          = glm::max(sums, Radius(glm::abs(q.start_) + glm::abs(q.end_)));
    }
    const Point center = sum.Rounded(), u = (corners[0] * .5 + corners[2] * (-.5)).Rounded(),
                v      = (corners[1] * .5 + corners[3] * (-.5)).Rounded();
    const double cross = u.x * v.y - u.y * v.x;
    if (std::abs(Pair::Exact(u).Orientation(Pair::Exact(v))) != 1 || !std::isfinite(cross) ||
        cross == 0.) {
        return {};
    }
    const double x = glm::dot(u, u) - glm::dot(v, v), y = 2. * glm::dot(u, v);
    if (!std::isfinite(x) || !std::isfinite(y)) {
        return {};
    }
    const auto   unit = DrawingDirection(.5 * DrawingAngle({x, y}));
    const Point  axis = u * unit.x + v * unit.y, minor = v * unit.x - u * unit.y;
    const double length = DrawingLength(axis), ratio = DrawingLength(minor) / length;
    if (!(ratio > 0. && ratio <= 1.)) {
        return {};
    }

    const Point offset = glm::max(Radius(u), Radius(v)), rounded = Add(cell, Radius(center));
    const Point cornerLimit = Add(Add(local, offset), rounded);
    const Point controlLimit =
        Add(Add(local, Add(offset, offset)), Add(Add(rounded, controls), sums));
    const std::array<Point, 4> directions{u, v, -u, -v};
    Point                      farthest{};
    for (unsigned i = 0; i < 4; ++i) {
        const auto origin = Pair::Exact(center), from = Pair::Exact(directions[i]);
        const auto corner = corners[i] - origin - from;
        const auto control =
            Pair::Exact(At(path, i).apex_) - origin - from - Pair::Exact(directions[(i + 1) % 4]);
        if (!corner.Fits(cornerLimit) || !control.Fits(controlLimit)) {
            return {};
        }
        for (const auto& gap : {corner, control}) {
            farthest = glm::max(farthest, Point{gap.x_.Bound(), gap.y_.Bound()});
        }
    }
    const double threshold = std::sqrt(std::numeric_limits<double>::epsilon());
    const auto   along     = [&](Point direction) {
        return glm::dot(farthest, glm::abs(direction)) / length;
    };
    if (!(along(axis) <= length * threshold &&
          along({-axis.y, axis.x}) <= std::abs(cross) / length * threshold)) {
        return {};
    }
    return EllipseArc{center, axis, ratio, 0., 2. * std::numbers::pi};
}

/**
 * @brief Canonicalizes endpoint order and signed zeros before comparing equal chords.
 * @param q Admitted quadratic.
 * @return Lexicographic support key.
 */
std::array<double, 7> Key(const ConicSegment& q) noexcept {
    auto a = q.start_, b = q.end_;
    if (std::pair{a.x, a.y} > std::pair{b.x, b.y}) {
        std::swap(a, b);
    }
    return {a.x + 0., a.y + 0., b.x + 0., b.y + 0., q.apex_.x + 0., q.apex_.y + 0., q.weight_};
}

/**
 * @brief Extracts an axis pair from the longest chord's local symmetric matrix.
 * @param q Canonicalized conic data.
 * @param limit Permitted center rounding.
 * @return Candidate ellipse or no support.
 */
std::optional<EllipseArc> Candidate(const std::array<double, 7>& q, Point limit) noexcept {
    const auto [x, y, bx, by, hx, hy, w] = q;
    const Point  delta{bx - x, by - y}, mid = delta * .5, offset = Point(hx - x, hy - y) - mid;
    const double denom = 1. - w * w, k = w * w / denom, along = k / denom, chord = .25 / denom;
    const auto   c      = mid - offset * k;
    const auto [cx, ex] = N::Split(x, c.x);
    const auto [cy, ey] = N::Split(y, c.y);
    if (!(std::abs(ex) <= limit.x && std::abs(ey) <= limit.y)) {
        return {};
    }
    const double xx = offset.x * offset.x * along + delta.x * delta.x * chord;
    const double xy = offset.x * offset.y * along + delta.x * delta.y * chord;
    const double yy = offset.y * offset.y * along + delta.y * delta.y * chord;
    if (!(xx > 0. && yy > 0. && std::isfinite(xx) && std::isfinite(xy) && std::isfinite(yy))) {
        return {};
    }
    Point  major;
    double ratio;
    if (xy == 0.) {
        major = xx >= yy ? Point(std::sqrt(xx), 0.) : Point(0., std::sqrt(yy));
        ratio = std::sqrt(std::min(xx, yy) / std::max(xx, yy));
    } else {
        const double diff = xx - yy, large = .5 * (xx + yy + std::sqrt(diff * diff + 4. * xy * xy));
        const double small = (xx * yy - xy * xy) / large;
        const Point  axis  = xx >= yy ? Point(large - yy, xy) : Point(xy, large - xx);
        const auto   norm  = DrawingLength(axis);
        if (!(norm > 0. && std::isfinite(norm))) {
            return {};
        }
        major = axis * (std::sqrt(large) / norm);
        ratio = std::sqrt(small / large);
    }
    if (!(ratio > 0. && ratio <= 1.)) {
        return {};
    }
    return EllipseArc{
        {cx, cy},
        major, ratio, 0., 2. * std::numbers::pi
    };
}

/**
 * @brief Certifies normalized witnesses, tangent intersections, weights and a single winding.
 * @param path Closed conic chain.
 * @param e Proposed ellipse.
 * @param origin Candidate chord origin.
 * @param limit Local resolution.
 * @return True only for a complete traversal in one orientation.
 */
bool Verify(Path path, const EllipseArc& e, Point origin, Point limit) noexcept {
    const N    x{e.major_.x}, y{e.major_.y}, r{e.ratio_}, one{1.};
    const auto xx = x * x + r * r * (y * y), yy = y * y + r * r * (x * x),
               xy = x * y * (one - r * r), det = xx * yy - xy * xy;
    if (xx.Sign() != 1 || yy.Sign() != 1 || det.Sign() != 1) {
        return false;
    }
    const auto inner = [&](const Pair& a, const Pair& b) {
        return (yy * a.x_ * b.x_ + xx * a.y_ * b.y_ - xy * (a.x_ * b.y_ + a.y_ * b.x_)) / det;
    };
    const auto base = Pair::Exact(origin), center = Pair::Exact(e.center_) - base;
    const auto relative = [&](Point p) { return Pair::Exact(p) - base - center; };
    auto       a = relative(At(path, 0).start_), wa = a / inner(a, a).Root();
    if (!(wa - a).Fits(limit)) {
        return false;
    }
    int direction = 0, winding = 0;
    for (const auto& segment : path) {
        const auto& q = std::get<ConicSegment>(segment);
        const auto  b = relative(q.end_), p = relative(q.apex_), wb = b / inner(b, b).Root();
        const int   sign = a.Orientation(b);
        if (!(wb - b).Fits(limit) || std::abs(sign) != 1 || a.Orientation(p) != sign ||
            p.Orientation(b) != sign || (direction && sign != direction)) {
            return false;
        }
        direction    = sign;
        const auto h = inner(wa, wb), denom = one + h;
        if (denom.Sign() != 1 || (one - h).Sign() != 1 || !((wa + wb) / denom - p).Fits(limit) ||
            !(denom * N{.5}).Root().RoundsTo(q.weight_)) {
            return false;
        }
        const int first = a.y_.Sign(), last = b.y_.Sign();
        if (first == 2 || last == 2) {
            return false;
        }
        if ((first <= 0 && last > 0 && sign > 0) || (last <= 0 && first > 0 && sign < 0)) {
            winding += sign;
        }
        a  = b;
        wa = wb;
    }
    return std::abs(winding) == 1;
}
}

/**
 * @brief Classifies a complete chain of rational quadratics.
 * @param path Admitted closed path.
 * @return Certified complete ellipse or no match.
 */
std::optional<EllipseArc> DxfEllipse(std::span<const SketchSegment> path) noexcept {
    if (path.empty() || !std::holds_alternative<ConicSegment>(path.front()) ||
        !std::holds_alternative<ConicSegment>(path.back())) {
        return {};
    }
    const auto& first = At(path, 0);
    Point       low = first.start_, high = low;
    auto        best     = Key(first);
    double      longest  = 0.;
    bool        quarters = path.size() == 4, validChords = true;
    for (std::size_t i = 0; i < path.size(); ++i) {
        const auto* q = std::get_if<ConicSegment>(&path[i]);
        if (!q || q->start_ != At(path, i ? i - 1 : path.size() - 1).end_ ||
            !(q->weight_ > 1.e-9 && q->weight_ < 1. - 1.e-6)) {
            return {};
        }
        quarters &= q->weight_ == std::numbers::sqrt2 * .5;
        low                 = glm::min(low, q->start_);
        high                = glm::max(high, q->start_);
        const auto   delta  = q->end_ - q->start_;
        const double length = glm::dot(delta, delta);
        validChords &= length > 0. && std::isfinite(length);
        if (length > longest || (length == longest && Key(*q) < best)) {
            best    = Key(*q);
            longest = length;
        }
    }

    if (!quarters && !validChords) {
        return {};
    }
    const Point local{Resolution(low.x, high.x), Resolution(low.y, high.y)};
    auto        ellipse = quarters ? Quarters(path, local) : Candidate(best, local);
    if (!ellipse || (!quarters && !Verify(path, *ellipse, {best[0], best[1]}, local))) {
        return {};
    }
    auto& axis = ellipse->major_;
    if (axis.x < 0. || (axis.x == 0. && axis.y < 0.)) {
        axis = -axis;
    }
    if (const auto arc = ConicEllipseArc(first.start_, first.apex_, first.end_, first.weight_)) {
        const auto normalized = [](Point v) { return v / std::max(std::abs(v.x), std::abs(v.y)); };
        if (glm::dot(normalized(axis), normalized(arc->major_)) < 0.) {
            axis = -axis;
        }
    }
    return ellipse;
}

}
