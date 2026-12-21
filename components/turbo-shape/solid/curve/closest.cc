/**
 * @file closest.cc
 * @brief Searches rational Bezier spans by isolating stationary distances in Bernstein form.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#include "closest.h"

#include "ray.h"

#include "solid/datum/points.h"

#include "solid/nurbs/bezier-span.h"
#include "solid/nurbs/homogeneous.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numeric>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid {
namespace {
using Point      = glm::dvec3;
using Polynomial = std::array<double, 48>;

/**
 * @brief Constructs binomial coefficients up to the largest distance derivative degree.
 * @return Pascal triangle indexed by degree then control number.
 */
constexpr auto Binomials() {
    std::array<Polynomial, 48> table{};
    for (unsigned n = 0; n < 48; ++n) {
        table[n][0] = table[n][n] = 1.;
        for (unsigned j = 1; j < n; ++j) {
            table[n][j] = table[n - 1][j - 1] + table[n - 1][j];
        }
    }
    return table;
}

/**
 * @brief Forms the numerator of the squared distance derivative without division by a weight.
 * @param controls Clamped homogeneous Bezier polygon.
 * @param target Query point.
 * @param axis Unit direction removed for line distance, zero for point distance.
 * @param coeff Bernstein coefficients of degree three times the span degree minus one.
 * @return False if the span is singular or outside the numeric range.
 */
bool Stationary(std::span<const glm::dvec4> controls, Point target, Point axis, Polynomial& coeff) {
    static constexpr auto kChoose = Binomials();
    const auto            n       = unsigned(controls.size() - 1);

    /*
     * With Q = X - W target, the stationary equation is
     * Q dot (W Q' - W' Q) = 0. Positive weights remove the denominator
     * without introducing poles. A common weight scale cancels out.
     */
    double scale = 0.;
    for (auto p : controls) {
        scale = std::max(scale, p.w);
    }
    std::array<glm::dvec4, 17> q;
    for (unsigned i = 0; i <= n; ++i) {
        if (!(controls[i].w > 0.)) {
            return false;
        }
        const auto p = controls[i] / scale;
        if (!(p.w > 0.)) {
            return false;
        }
        const auto delta = Point(p) - p.w * target;
        q[i]             = {delta - axis * glm::dot(axis, delta), p.w};
    }
    std::array<Point, 32> velocity{};
    for (unsigned i = 0; i <= n; ++i) {
        for (unsigned j = 0; j < n; ++j) {
            const auto delta = q[j + 1] - q[j];
            velocity[i + j] +=
                kChoose[n][i] * kChoose[n - 1][j] * (q[i].w * Point(delta) - delta.w * Point(q[i]));
        }
    }
    for (unsigned i = 0; i <= n; ++i) {
        for (unsigned j = 0; j < 2 * n; ++j) {
            coeff[i + j] += kChoose[n][i] * glm::dot(Point(q[i]), velocity[j]);
        }
    }
    for (unsigned i = 0; i < 3 * n; ++i) {
        coeff[i] /= kChoose[3 * n - 1][i];
        if (!std::isfinite(coeff[i])) {
            return false;
        }
    }
    return true;
}

/**
 * @brief Tests endpoints and isolated extrema on one bounded rational span.
 */
template <class Visitor>
class Search {
public:

    /**
     * @brief Shares the current minimum across knot spans.
     * @param controls Homogeneous Bezier polygon.
     * @param range Native knot interval.
     * @param target Fixed point in model space.
     * @param axis Unit ray direction or zero for a point.
     * @param visit Receives each finite candidate before this search returns.
     */
    Search(
        std::span<const glm::dvec4> controls,
        glm::dvec2                  range,
        Point                       target,
        Point                       axis,
        const Visitor&              visit)
        : controls_(controls), range_(range), target_(target), axis_(axis), visit_(visit) {
    }

    /**
     * @brief Minimizes the distance over this piece including both knot limits.
     * @return True if all necessary evaluations succeeded.
     */
    bool Run() {
        const auto range = range_;
        if (!Test(range.x) || !Test(range.y)) {
            return false;
        }
        if (controls_.size() == 2) {
            const auto a = controls_[0], b = controls_[1];
            const auto start = Point(a) / a.w - target_, edge = Point(b) / b.w - target_ - start;
            const auto project = [&](Point direction) {
                const auto v      = edge - direction * glm::dot(edge, direction);
                const auto w      = start - direction * glm::dot(start, direction);
                const auto square = glm::dot(v, v), numerator = -glm::dot(v, w);
                if (!std::isfinite(square) || !std::isfinite(numerator)) {
                    return false;
                }
                if (!(numerator > 0. && numerator < square)) {
                    return true;
                }
                const auto t = numerator / square, scale = std::max(a.w, b.w);
                const auto left = t * (a.w / scale), right = (1. - t) * (b.w / scale);
                return Test(std::lerp(range.x, range.y, left / (left + right)));
            };
            return project(axis_) && (axis_ == Point(0.) || project(Point(0.)));
        }
        const auto solve = [&](Point axis) {
            Polynomial poly{};
            return Stationary(controls_, target_, axis, poly) &&
                   Roots(poly, 3 * unsigned(controls_.size() - 1) - 1, range.x, range.y, 0);
        };
        if (axis_ == Point(0.)) {
            return solve(axis_);
        }

        /*
         * Squared distance to a ray is C1 at its origin plane. On the
         * back half-space use point distance, ahead use perpendicular
         * distance. A positive control hull can rule out either branch.
         */
        bool ahead = false, behind = false;
        for (const auto h : controls_) {
            const auto depth = glm::dot(Point(h) - h.w * target_, axis_);
            if (!std::isfinite(depth) || !(h.w > 0.)) {
                return false;
            }
            ahead |= depth >= 0.;
            behind |= depth < 0.;
        }
        return (!behind || solve(Point(0.))) && (!ahead || solve(axis_));
    }

private:

    /**
     * @brief Evaluates an attainable parameter and retains the better candidate.
     * @param t Native parameter on this piece.
     * @return False for a nonfinite point or distance.
     */
    bool Test(double t) {
        auto h = t == range_.x ? controls_.front() : controls_.back();
        if (t != range_.x && t != range_.y) {
            const double               u = (t - range_.x) / (range_.y - range_.x);
            std::array<glm::dvec4, 17> net;
            std::ranges::copy(controls_, net.begin());
            for (std::size_t n = controls_.size() - 1; n > 0; --n) {
                for (std::size_t j = 0; j < n; ++j) {
                    net[j] = (1. - u) * net[j] + u * net[j + 1];
                }
            }
            h = net.front();
        }
        if (!(h.w > 0. && Detail::CanDivide(h.w))) {
            return false;
        }
        const auto   p = Point(h) / h.w, delta = p - target_;
        const double distance = glm::length(delta - axis_ * std::max(0., glm::dot(delta, axis_)));
        if (!std::isfinite(distance)) {
            return false;
        }
        visit_(CurvePoint{p, t, distance});
        return true;
    }

    /**
     * @brief Solves a single sign variation using Horner evaluation on the better conditioned half.
     * @param coeff Bernstein coefficients.
     * @param n Polynomial degree.
     * @return Unit root or no value to request further subdivision.
     */
    static std::optional<double> Single(const Polynomial& coeff, unsigned n) noexcept {
        static constexpr auto kChoose = Binomials();
        Polynomial            scaled;
        for (unsigned i = 0; i <= n; ++i) {
            scaled[i] = coeff[i] * kChoose[n][i];
        }
        double lo = 0., hi = 1., u = .5;
        for (unsigned step = 0; step < 16; ++step) {
            const bool reversed = u > .5;
            const auto z = reversed ? 1. - u : u, s = z / (1. - z);
            double     f = scaled[reversed ? 0 : n], df = 0.;
            for (unsigned j = 1; j <= n; ++j) {
                df = df * s + f;
                f  = f * s + scaled[reversed ? j : n - j];
            }
            if (f == 0.) {
                return u;
            }
            if (std::signbit(f) == std::signbit(coeff[0])) {
                lo = u;
            } else {
                hi = u;
            }
            // Differentiate (1-z)^n times the Horner polynomial with s=z/(1-z).
            const double slope  = df - double(n) * (1. - z) * f;
            const double change = slope == 0. ? 2. : f * (1. - z) * (1. - z) / slope;
            auto         next   = reversed ? u + change : u - change;
            if (!(next >= lo && next <= hi)) {
                next = std::midpoint(lo, hi);
            }
            if (std::abs(next - u) <= std::numeric_limits<double>::epsilon()) {
                return next;
            }
            u = next;
        }
        return {};
    }

    /**
     * @brief Prunes sign-definite intervals and splits at the midpoint in Bernstein form.
     * @param coeff Working derivative polynomial.
     * @param n Polynomial degree.
     * @param a Left endpoint.
     * @param b Right endpoint.
     * @param depth Current subdivision depth.
     * @return False if the precision or work bound is exhausted.
     */
    bool Roots(Polynomial coeff, unsigned n, double a, double b, unsigned depth) {
        unsigned changes  = 0;
        double   previous = 0.;
        for (unsigned i = 0; i <= n; ++i) {
            if (coeff[i] != 0.) {
                changes += previous != 0. && std::signbit(previous) != std::signbit(coeff[i]);
                previous = coeff[i];
            }
        }
        if (!changes) {
            return true;
        }
        if (changes == 1 && coeff[0] != 0. && coeff[n] != 0.) {
            if (const auto root = Single(coeff, n)) {
                return Test(std::lerp(a, b, *root));
            }
        }
        if (!budget_ || depth > 96) {
            return false;
        }
        --budget_;
        const auto mid = std::midpoint(a, b);
        if (mid == a || mid == b) {
            return Test(a) && Test(b);
        }

        /*
         * A stationary point rounded onto a span endpoint can retain a
         * residual sign at zero. Interpolate the last bracket in native
         * units once its width reaches one ulp of the complete span.
         */
        const auto range = range_;
        if (b - a <= std::numeric_limits<double>::epsilon() * (range.y - range.x)) {
            const auto scale = std::abs(coeff[0]) + std::abs(coeff[n]);
            const auto t     = scale > 0. ? std::lerp(a, b, std::abs(coeff[0]) / scale) : mid;
            return Test(t) && Test(a) && Test(b);
        }
        Polynomial left{}, right{};
        left[0]  = coeff[0];
        right[n] = coeff[n];
        for (unsigned k = 1; k <= n; ++k) {
            for (unsigned i = 0; i <= n - k; ++i) {
                coeff[i] = .5 * coeff[i] + .5 * coeff[i + 1];
            }
            left[k]      = coeff[0];
            right[n - k] = coeff[n - k];
        }
        return (left[n] != 0. || Test(mid)) && Roots(left, n, a, mid, depth + 1) &&
               Roots(right, n, mid, b, depth + 1);
    }

    /**
     * @brief Borrowed piece, fixed target and shared candidate.
     */
    std::span<const glm::dvec4> controls_;
    glm::dvec2                  range_;
    Point                       target_, axis_;
    const Visitor&              visit_;

    /**
     * @brief Per-span split allowance for at most 47 stationary roots.
     */
    unsigned budget_ = 4096;
};

/**
 * @brief Searches every positive-weight spline span for the closest point.
 * @param curve Bounded spatial spline with continuous interior knots.
 * @param target Finite query in model units.
 * @param axis Unit ray direction or zero for a single point.
 * @return Closest point in the native domain or no value on invalid or unresolved input.
 */
std::optional<CurvePoint> Nearest(const Curve& curve, Point target, Point axis) {
    if (!Detail::Finite(target)) {
        return {};
    }
    CurvePoint result{{}, 0., std::numeric_limits<double>::infinity()};
    const auto visit = [&](const CurvePoint& p) {
        const auto tie = axis == Point(0.)
                             ? 0.
                             : 16. * std::numeric_limits<double>::epsilon() * (1. + p.distance_);
        if (p.distance_ + tie < result.distance_ ||
            (std::abs(p.distance_ - result.distance_) <= tie && p.parameter_ < result.parameter_)) {
            result = p;
        }
    };
    const auto& space = curve.Space();
    const auto  d     = space.Degree();
    const auto  k     = space.Knots();
    for (std::size_t i = d; i < space.Count(); ++i) {
        if (k[i] == k[i + 1]) {
            continue;
        }
        if (k[i] > space.Range().x && k[i - d] == k[i]) {
            return {};
        }
        std::array<glm::dvec4, 17> net;
        std::copy_n(curve.Controls().begin() + (i - d), d + 1, net.begin());
        if (!Detail::BezierSpan(space, i, k[i], k[i + 1], net) ||
            !Search(
                 std::span<const glm::dvec4>(net.data(), d + 1),
                 glm::dvec2(k[i], k[i + 1]),
                 target,
                 axis,
                 visit)
                 .Run()) {
            return {};
        }
    }
    const auto point = curve.Point(result.parameter_);
    if (!point) {
        return {};
    }
    result.point_    = *point;
    const auto delta = *point - target;
    result.distance_ = glm::length(delta - axis * std::max(0., glm::dot(delta, axis)));
    if (!std::isfinite(result.distance_)) {
        return {};
    }
    return result;
}

}

/**
 * @brief Finds the global nearest point on a spline to a forward half-line.
 * @param curve Continuous positive-weight spline.
 * @param origin Finite ray origin.
 * @param direction Nonzero forward vector.
 * @param tolerance Finite positive requested precision in model units.
 * @return Point pair with native curve parameter or no result for invalid data or exhausted work.
 */
std::optional<CurveRayPoint>
ClosestToRay(const Curve& curve, glm::dvec3 origin, glm::dvec3 direction, double tolerance) {
    const auto axis = UnitDirection(direction);
    if (!axis || !(tolerance > 0. && std::isfinite(tolerance))) {
        return {};
    }
    const auto best = Nearest(curve, origin, *axis);
    if (!best) {
        return {};
    }
    const auto onRay = origin + *axis * std::max(0., glm::dot(best->point_ - origin, *axis));
    if (!Detail::Finite(onRay)) {
        return {};
    }
    return CurveRayPoint{*best, onRay};
}

}
