/**
 * @file meeting-levels.cc
 * @brief Finds signed extrusion distances to analytic supports.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "face-surface.h"
#include "direction-plane.h"
#include "solid/affine/orthogonal.h"
#include "solid/curve/drawing-angle.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace XOS::TS::Solid {

namespace {
using Point  = glm::dvec3;
using Kind   = FaceSurfaceKind;
using Values = std::vector<double>;

/**
 * @brief Evaluates a polynomial and the absolute Horner bound in coefficient order.
 * @param c Coefficients from constant to leading term.
 * @param t Evaluation parameter.
 * @return Value and bound.
 */
glm::dvec2 Evaluate(std::span<const double> c, double t) noexcept {
    double v = 0., m = 0.;
    for (auto i = c.rbegin(); i != c.rend(); ++i) {
        v = v * t + *i;
        m = m * std::abs(t) + std::abs(*i);
    }
    return {v, m};
}

/**
 * @brief Sorts roots in total order and merges near duplicates in place.
 * @param out Occupied root buffer.
 * @param eps Relative coalescing threshold.
 * @return Number of retained roots.
 */
std::size_t Merge(std::span<double> out, double eps) {
    std::ranges::sort(out, [](double a, double b) {
        return a < b || (a == b && std::signbit(a) && !std::signbit(b));
    });
    std::size_t count = 0;
    for (auto x : out) {
        if (!count || std::abs(x - out[count - 1]) > eps * (1. + std::abs(x))) {
            out[count++] = x;
        }
    }
    return count;
}

/**
 * @brief At most five cubic candidates and eleven quartic candidates before merging.
 */
using Roots = std::array<double, 11>;

/**
 * @brief Isolates the real roots of a polynomial of degree at most four.
 * @param c Ascending coefficients.
 * @param out Candidate root storage.
 * @return Number of real roots including near-tangent contacts.
 */
std::size_t RealRoots(std::span<const double> c, Roots& out) {
    double top = 0.;
    for (auto x : c) {
        if (!std::isfinite(x)) {
            return 0;
        }
        top = std::max(top, std::abs(x));
    }
    while (!c.empty() && std::abs(c.back()) <= 1.e-14 * top) {
        c = c.first(c.size() - 1);
    }
    if (c.size() < 2) {
        return 0;
    }
    if (c.size() == 2) {
        out[0] = -c[0] / c[1];
        return 1;
    }
    if (c.size() == 3) {
        const double disc = c[1] * c[1] - 4. * c[2] * c[0];
        if (disc < -1.e-14 * c[1] * c[1]) {
            return 0;
        }
        const auto q = -.5 * (c[1] + std::copysign(std::sqrt(std::max(0., disc)), c[1]));
        if (q == 0.) {
            out[0] = 0.;
            return 1;
        }
        out[0] = q / c[2];
        out[1] = c[0] / q;
        return Merge(std::span(out).first(2), 1.e-12);
    }
    std::array<double, 4> derivative;
    double                bound = 0.;
    for (std::size_t i = 1; i < c.size(); ++i) {
        derivative[i - 1] = double(i) * c[i];
        bound             = std::max(bound, std::abs(c[i - 1] / c.back()));
    }
    bound += 1.;
    Roots       critical;
    const auto  count    = RealRoots(std::span(derivative).first(c.size() - 1), critical);
    std::size_t n        = 0;
    double      previous = -bound;
    for (std::size_t i = 0; i <= count; ++i) {
        const auto next = i < count ? critical[i] : bound;
        if (i < count) {
            const auto value = Evaluate(c, next);
            if (std::abs(value.x) <= 1.e-12 * value.y) {
                out[n++] = next;
            }
            if (!(std::abs(next) < bound)) {
                continue;
            }
        }
        double lo = previous, hi = next;
        previous        = next;
        const auto left = Evaluate(c, lo).x, right = Evaluate(c, hi).x;
        if (left == 0. || right == 0. || (left < 0.) == (right < 0.)) {
            continue;
        }
        for (unsigned k = 0; k < 200; ++k) {
            const double mid = .5 * (lo + hi);
            if (mid == lo || mid == hi) {
                break;
            }
            if ((Evaluate(c, mid).x < 0.) == (left < 0.)) {
                lo = mid;
            } else {
                hi = mid;
            }
        }
        out[n++] = .5 * (lo + hi);
    }
    return Merge(std::span(out).first(n), 1.e-9);
}

/**
 * @brief Appends roots of a quadratic in the order used by the extrusion query.
 * @param a Quadratic term.
 * @param b Half the linear term.
 * @param c Constant term.
 * @param out Accumulated finite offsets.
 */
void Quadratic(double a, double b, double c, Values& out) {
    if (std::abs(a) <= 16. * std::numeric_limits<double>::epsilon()) {
        if (b != 0.) {
            out.push_back(-c / (2. * b));
        }
        return;
    }
    const auto disc = b * b - a * c;
    if (disc >= 0.) {
        const auto q = -(b + std::copysign(std::sqrt(disc), b));
        if (q == 0.) {
            out.push_back(0.);
        } else {
            out.push_back(q / a);
            out.push_back(c / q);
        }
    }
}

/**
 * @brief Computes normal offsets to the surface before clipping by face trims.
 * @param s Support with unit direction.
 * @param plane Reference plane.
 * @param points Line origins.
 * @param exact Whether a torus requires actual crossings.
 * @return Ordered offsets in model units.
 */
Values
Levels(const FaceSurface& s, const PlaneForm& plane, std::span<const Point> points, bool exact) {
    auto n = glm::cross(plane.du_, plane.dv_);
    if (!Detail::Unitize(n)) {
        return {};
    }
    Values out;
    if (s.kind_ == Kind::TORUS && !exact) {
        const auto h = glm::dot(s.origin_ - plane.origin_, n);
        out          = {h - s.radius_ - s.minor_, h + s.radius_ + s.minor_};
    } else {
        out.reserve(points.size() * (s.kind_ == Kind::TORUS ? 4 : 2));
        const auto   m = glm::dot(n, s.axis_);
        const auto   u = n - s.axis_ * m;
        const double cosine =
            s.kind_ == Kind::CONE ? Detail::DrawingDirection(s.half_angle_).x : 0.;
        const auto c2 = cosine * cosine, r2 = s.radius_ * s.radius_;
        for (auto point : points) {
            const auto w = point - s.origin_;
            const auto p = glm::dot(w, s.axis_), h = glm::dot(w, n), square = glm::dot(w, w);
            switch (s.kind_) {
            case Kind::PLANE:
                if (m != 0.) {
                    out.push_back(glm::dot(s.origin_ - point, s.axis_) / m);
                }
                break;
            case Kind::CYLINDER: {
                const auto v = w - s.axis_ * p;
                Quadratic(glm::dot(u, u), glm::dot(u, v), glm::dot(v, v) - r2, out);
                break;
            }
            case Kind::CONE:   Quadratic(m * m - c2, p * m - c2 * h, p * p - c2 * square, out); break;
            case Kind::SPHERE: Quadratic(1., h, square - r2, out); break;
            case Kind::TORUS:  {
                const auto       a = square + r2 - s.minor_ * s.minor_, r = 4. * r2;
                const std::array c{
                    a * a - r * (square - p * p),
                    4. * h * a - 2. * r * (h - p * m),
                    4. * h * h + 2. * a - r * (1. - m * m),
                    4. * h,
                    1.};
                Roots      roots;
                const auto count = RealRoots(c, roots);
                out.insert(out.end(), roots.begin(), roots.begin() + count);
                break;
            }
            }
        }
    }
    std::erase_if(out, [](double t) { return !std::isfinite(t); });
    return out;
}
}

/**
 * @brief Returns line meeting levels with the conservative torus envelope.
 * @param surface Analytic support.
 * @param plane Reference frame.
 * @param points World-space starting points.
 * @return Finite offsets in reference traversal order.
 */
std::vector<double> ExtendedLevels(
    const FaceSurface&          surface,
    const PlaneForm&            plane,
    std::span<const glm::dvec3> points) {
    return Levels(surface, plane, points, false);
}

/**
 * @brief Intersects each normal line with the analytic support including actual torus roots.
 * @param surface Analytic support.
 * @param plane Reference frame.
 * @param points World-space starting points.
 * @return Finite offsets in reference traversal order.
 */
std::vector<double> MeetingLevels(
    const FaceSurface&          surface,
    const PlaneForm&            plane,
    std::span<const glm::dvec3> points) {
    return Levels(surface, plane, points, true);
}

/**
 * @brief Intersects a single oriented line with the analytic support.
 * @param surface Analytic support.
 * @param axis Origin and direction of the line.
 * @return Signed distances or no value for an unusable axis.
 */
std::optional<std::vector<double>> MeetingLevelsOnAxis(
    const FaceSurface&  surface,
    const RotationAxis& axis) {
    const auto plane = Detail::DirectionPlane(axis.origin_, axis.direction_);
    if (!plane) {
        return {};
    }
    return MeetingLevels(surface, *plane, std::span(&axis.origin_, 1));
}

}
