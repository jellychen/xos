/**
 * @file projected-primitive.cc
 * @brief Certifies lines and arcs using Bernstein coefficient bounds.
 * @details C++20 adaptation of SolidCore projection. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "drawing-angle.h"
#include "projection-net.h"

#include "solid/sketch/outline-math.h"

#include <numbers>

#include <algorithm>
#include <cmath>
#include <limits>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid {

namespace Detail {
namespace {

using Point                 = glm::dvec2;
using Pole                  = glm::dvec3;
using Span                  = std::span<const Pole>;
constexpr double      kEps  = std::numeric_limits<double>::epsilon();
constexpr std::size_t kSize = Basis::MaxDegree() + 1;
using Row                   = std::array<double, kSize>;
using Product               = std::array<double, 2 * kSize - 1>;

/**
 * @brief Forms the binomial rows needed by every Bernstein product.
 * @return Coefficients through twice the maximum curve degree.
 */
constexpr auto Pascal() noexcept {
    std::array<Product, 2 * kSize - 1> table{};
    for (std::size_t n = 0; n < table.size(); ++n) {
        table[n][0] = 1.;
        for (std::size_t i = 1; i <= n; ++i) {
            table[n][i] = table[n][i - 1] * (double(n + 1 - i) / double(i));
        }
    }
    return table;
}

/**
 * @brief Computes product coefficients and bounds accumulation roundoff.
 * @param a First Bernstein row.
 * @param b Second Bernstein row.
 * @param out Destination, in ascending index order.
 * @return Absolute coefficient error or infinity on overflow.
 */
double Multiply(std::span<const double> a, std::span<const double> b, Product& out) noexcept {
    static constexpr auto choose = Pascal();
    const auto            count  = a.size() + b.size();
    std::fill_n(out.begin(), count - 1, 0.);
    double size = 0.;
    for (std::size_t i = 0; i < a.size(); ++i) {
        for (std::size_t j = 0; j < b.size(); ++j) {
            const double ratio =
                choose[a.size() - 1][i] * choose[b.size() - 1][j] / choose[count - 2][i + j];
            const double term = a[i] * b[j] * ratio;
            out[i + j] += term;
            if (!std::isfinite(out[i + j])) {
                return std::numeric_limits<double>::infinity();
            }
            size = std::max(size, std::abs(term));
        }
    }
    const double nu = (4. * count + 8.) * (.5 * kEps);
    return nu / (1. - nu) * size * count;
}

/**
 * @brief Bounds the sign of a b' minus b a' across an entire span.
 * @param a First row.
 * @param b Second row.
 * @param allowance Error from coordinate conversion.
 * @return Positive or negative direction, zero if not proved.
 */
int Sense(std::span<const double> a, std::span<const double> b, double allowance) noexcept {
    const auto d = a.size() - 1;
    Row        da, db;
    double     ma = 0., mb = 0., sa = 0., sb = 0.;
    for (std::size_t i = 0; i <= d; ++i) {
        ma = std::max(ma, std::abs(a[i]));
        mb = std::max(mb, std::abs(b[i]));
        if (i < d) {
            da[i] = (a[i + 1] - a[i]) * double(d);
            db[i] = (b[i + 1] - b[i]) * double(d);
            sa    = std::max(sa, std::abs(da[i]));
            sb    = std::max(sb, std::abs(db[i]));
        }
    }

    Product      left, right;
    const double e1 = Multiply(a, std::span(db).first(d), left);
    const double e2 = Multiply(b, std::span(da).first(d), right);
    const double error =
        (ma * sb + mb * sa) * kEps * 128. * double((d + 1) * (d + 1)) + e1 + e2 + allowance;
    bool positive = true, negative = true;
    for (std::size_t i = 0; i < 2 * d; ++i) {
        const double v = left[i] - right[i];
        positive &= v > error;
        negative &= v < -error;
    }
    return int(positive) - int(negative);
}

/**
 * @brief Returns a dehomogenized planar pole.
 * @param p Positive-weight control.
 * @return Cartesian point.
 */
Point Cartesian(Pole p) noexcept {
    return Point(p) / p.z;
}

/**
 * @brief Proves both chord containment and strict forward motion.
 * @param span Positive-weight Bezier controls.
 * @param start First point of the whole curve.
 * @param axis Traversal unit direction.
 * @param length Whole chord length.
 * @param tolerance Permitted departure.
 * @param error Projection roundoff.
 * @return True when the chord is a valid replacement.
 */
bool Straight(
    Span   span,
    Point  start,
    Point  axis,
    double length,
    double tolerance,
    double error) noexcept {
    Row        w, v;
    const auto n = span.size();
    for (std::size_t i = 0; i < n; ++i) {
        const Point  p = Cartesian(span[i]) - start;
        const double s = glm::dot(p, axis);
        if (std::abs(p.x * axis.y - p.y * axis.x) + error > tolerance || s < -tolerance + error ||
            s > length + tolerance - error) {
            return false;
        }
        w[i] = span[i].z;
        v[i] = s * w[i];
    }
    return Sense(std::span(w).first(n), std::span(v).first(n), error * double(n * n) * 32.) > 0;
}

/**
 * @brief Checks radial error and angular monotonicity in homogeneous Bernstein form.
 * @param span One projected Bezier span.
 * @param center Candidate center.
 * @param radius Candidate radius.
 * @param tolerance Maximum radial error.
 * @param source Projection roundoff.
 * @param work Remaining pole visits.
 * @param total Accumulated signed sweep of this span.
 * @param depth Number of midpoint subdivisions.
 * @return False on an unproved radius, turn reversal or exhausted budget.
 */
bool Circular(
    Span         span,
    Point        center,
    double       radius,
    double       tolerance,
    double       source,
    std::size_t& work,
    double&      total,
    unsigned     depth = 0) noexcept {
    const auto n = span.size();
    if (work < n) {
        return false;
    }
    work -= n;
    Row    x, y, w;
    double minimum = 1., mx = 0., my = 0., mw = 0.;
    for (std::size_t i = 0; i < n; ++i) {
        w[i]    = span[i].z;
        x[i]    = span[i].x - center.x * w[i];
        y[i]    = span[i].y - center.y * w[i];
        minimum = std::min(minimum, w[i]);
        mx      = std::max(mx, std::abs(x[i]));
        my      = std::max(my, std::abs(y[i]));
        mw      = std::max(mw, w[i]);
    }
    const double error = source + (glm::length(center) + radius) * kEps * (depth + 1.) * 128. * n;
    const double bound = tolerance - error;
    if (!(bound > 0. && minimum >= 1.e-12)) {
        return false;
    }
    Product      xx, yy, ww;
    const auto   xs = std::span(x).first(n), ys = std::span(y).first(n), ws = std::span(w).first(n);
    const double r2    = radius * radius;
    const double scale = mx * mx + my * my + r2 * (mw * mw);
    const double noise = scale * kEps * 256. * double(n * n) + Multiply(xs, xs, xx) +
                         Multiply(ys, ys, yy) + r2 * Multiply(ws, ws, ww);
    double residual = 0.;
    for (std::size_t i = 0; i < 2 * n - 1; ++i) {
        residual = std::max(residual, std::abs(xx[i] + yy[i] - r2 * ww[i]));
    }
    if (!((residual + noise) / (minimum * minimum) <= bound * (2. * radius - bound))) {
        return false;
    }

    const int    sign = Sense(xs, ys, error * std::max(mx, my) * double(n * n) * 32.);
    const auto   a = Cartesian(span.front()) - center, b = Cartesian(span.back()) - center;
    const auto   mid    = a + b;
    const double length = glm::length(mid);
    if (sign && length > radius * 1.e-8 && std::ranges::all_of(span, [&](Pole p) {
            return glm::dot(Cartesian(p) - center, mid) > error * length;
        })) {
        const double sweep = Outline::Detail::Direction({glm::dot(a, b), a.x * b.y - a.y * b.x});
        if (!(sign * sweep > 0.) || total * sweep < 0.) {
            return false;
        }
        total += sweep;
        return true;
    }

    /*
     * Radius was already proved. Subdivide solely to separate the half
     * planes and prove a signed sweep without wrapping across a turn.
     */
    if (depth == 12) {
        return false;
    }
    std::array<Pole, kSize> left, right;
    std::copy(span.begin(), span.end(), right.begin());
    for (std::size_t i = 0; i < n; ++i) {
        left[i] = right[0];
        for (std::size_t j = 1; j < n - i; ++j) {
            right[j - 1] = (right[j - 1] + right[j]) * .5;
        }
    }
    return Circular(
               std::span(left).first(n),
               center,
               radius,
               tolerance,
               source,
               work,
               total,
               depth + 1) &&
           Circular(
               std::span(right).first(n),
               center,
               radius,
               tolerance,
               source,
               work,
               total,
               depth + 1);
}

/**
 * @brief Projects a Cartesian point into a drawing plane.
 * @param plane Orthonormal frame.
 * @param v World coordinates.
 * @return Local coordinates.
 */
Point Local(const PlaneForm& plane, Pole v) noexcept {
    const auto p = v - plane.origin_;
    return {glm::dot(p, plane.du_), glm::dot(p, plane.dv_)};
}

}

/**
 * @brief Certifies a whole line or circular arc before the spline fallback.
 * @param curve Source spline with native parameters.
 * @param range Ordered interval.
 * @param forward Whether traversal follows the parameter.
 * @param ends Evaluated endpoints in traversal order.
 * @param plane Orthonormal target.
 * @param tolerance Absolute reading tolerance.
 * @param work Remaining analytic budget, including radial checks.
 * @return Single certified primitive or no value.
 */
std::optional<PlanarPiece> ReadPrimitive(
    const Curve&       curve,
    glm::dvec2         range,
    bool               forward,
    const SpatialLine& ends,
    const PlaneForm&   plane,
    double             tolerance,
    std::size_t&       work) {
    const auto        d     = curve.Space().Degree();
    const std::size_t width = d + 1;
    auto              net   = ClipProjection(d, curve.Space().Knots(), curve.Controls(), range);
    if (!net) {
        return {};
    }

    /*
     * Extract only active spans and keep their normalized controls contiguous.
     * The analytic pass is bounded independently from the exact spline path.
     */
    const auto&       k      = net->knots_;
    const auto        axis   = glm::cross(plane.du_, plane.dv_);
    const double      level  = glm::dot(ends[0] - plane.origin_, axis);
    const double      offset = glm::length(plane.origin_);
    std::vector<Pole> controls;
    controls.reserve(std::min<std::size_t>(8192, (net->controls_.size() - d) * width));
    bool   rational = false;
    double error    = 0.;
    for (std::size_t i = d; i < net->controls_.size(); ++i) {
        if (k[i] == k[i + 1]) {
            continue;
        }
        if (controls.size() >= 256 * width || controls.size() + width > 8192) {
            return {};
        }
        auto part = ClipProjection(d, k, net->controls_, {k[i], k[i + 1]});
        if (!part || part->controls_.size() != width) {
            return {};
        }
        double maxWeight = 0.;
        for (auto p : part->controls_) {
            maxWeight = std::max(maxWeight, p.w);
        }
        for (auto p : part->controls_) {
            const double w = p.w / maxWeight;
            const Pole   v = Pole(p) / p.w;
            const double roundoff =
                (std::abs(v.x) + std::abs(v.y) + std::abs(v.z) + offset) * kEps * 256.;
            const auto local = Local(plane, v);
            if (!(w >= 1.e-12 && roundoff < tolerance * .1 && std::isfinite(local.x) &&
                  std::isfinite(local.y) &&
                  std::abs(glm::dot(v - plane.origin_, axis) - level) + roundoff <= tolerance)) {
                return {};
            }
            error = std::max(error, roundoff);
            rational |= 1. - w > kEps * 64.;
            controls.emplace_back(local * w, w);
        }
    }
    if (controls.empty()) {
        return {};
    }
    if (!forward) {
        std::ranges::reverse(controls);
    }
    const auto a = Local(plane, ends[0]), b = Local(plane, ends[1]);
    if (glm::distance(Cartesian(controls.front()), a) + error > tolerance ||
        glm::distance(Cartesian(controls.back()), b) + error > tolerance) {
        return {};
    }
    const double length = glm::distance(a, b);
    const double bend   = std::min(tolerance, std::max(1.e-5, error * 10.));
    bool         linear = length > tolerance;
    for (std::size_t i = 0; i < controls.size(); i += width) {
        if (i && glm::distance(Cartesian(controls[i - 1]), Cartesian(controls[i])) + 2. * error >
                     tolerance) {
            return {};
        }
        if (linear &&
            !Straight(Span(controls).subspan(i, width), a, (b - a) / length, length, bend, error)) {
            linear = false;
        }
    }

    const auto line = linear ? std::optional<PlanarPiece>(PlanarLine{a, b}) : std::nullopt;
    if (!rational) {
        return line;
    }
    if (linear) {
        const auto first     = Cartesian(controls.front());
        const auto delta     = Cartesian(controls.back()) - first;
        double     departure = 0.;
        for (auto p : controls) {
            const auto v = Cartesian(p) - first;
            departure    = std::max(departure, std::abs(delta.x * v.y - delta.y * v.x));
        }
        if (departure / glm::length(delta) <= 1.e-5) {
            return line;
        }
    }

    const double t    = forward ? range.x : range.y,
                 step = forward ? range.y - range.x : range.x - range.y;
    const auto p = curve.Point(t + step * (5. / 16.)), s = curve.Point(t + step * (11. / 16.));
    if (!p || !s) {
        return line;
    }
    const auto   q = Local(plane, *p) - a, r = Local(plane, *s) - a;
    const double det = 2. * (q.x * r.y - q.y * r.x);
    if (!(std::abs(det) >= 1.e-300 && std::isfinite(det))) {
        return line;
    }
    const double qq = glm::dot(q, q), rr = glm::dot(r, r);
    const Point  shift{(qq * r.y - rr * q.y) / det, (q.x * rr - r.x * qq) / det};
    const auto   center = a + shift;
    const double radius = glm::length(shift);
    if (!(radius > tolerance && std::isfinite(radius) && std::isfinite(center.x) &&
          std::isfinite(center.y))) {
        return line;
    }

    double sweep = 0.;
    for (std::size_t i = 0; i < controls.size(); i += width) {
        double turn = 0.;
        if (!Circular(
                Span(controls).subspan(i, width), center, radius, tolerance, error, work, turn) ||
            sweep * turn < 0.) {
            return line;
        }
        sweep += turn;
    }

    constexpr double tau   = 2. * std::numbers::pi;
    const double     start = Outline::Detail::Direction(a - center);
    const Point      end   = center + DrawingDirection(start + sweep) * radius;
    const double     angle = tolerance / radius;
    if (glm::distance(end, b) + error > std::min(tolerance, 5.e-7) ||
        std::abs(sweep) > tau + angle || std::abs(sweep) < angle) {
        return line;
    }
    if (length < tolerance) {
        if (std::abs(std::abs(sweep) - tau) > angle) {
            return line;
        }
        sweep = std::copysign(tau, sweep);
    }
    return CircularArc{
        center, radius, start <= -std::numbers::pi ? std::numbers::pi : start, sweep};
}

}

}
