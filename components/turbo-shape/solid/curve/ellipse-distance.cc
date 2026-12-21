/**
 * @file ellipse-distance.cc
 * @brief Finds closest pairs on bounded elliptic arcs with analytical and interval queries.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#include "ellipse-distance.h"

#include "solid/datum/points.h"
#include "solid/nurbs/homogeneous.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>
#include <numeric>
#include <queue>

#include <glm/geometric.hpp>

namespace XOS::TS::Solid {

namespace {
using Point = glm::dvec3;
using Range = glm::dvec2;

/**
 * @brief Full turn in native angular units.
 */
constexpr double kTurn = 2. * std::numbers::pi;

/**
 * @brief Rejects nonfinite positions and coordinates outside the query range.
 * @param p World point.
 * @return True for a point inside the model coordinate box.
 */
bool Admissible(Point p) noexcept {
    return Detail::Finite(p) && std::max({std::abs(p.x), std::abs(p.y), std::abs(p.z)}) <= 1.e9;
}

/**
 * @brief Checks the analytic frame and allowed radii.
 * @param e Ellipse or circle descriptor.
 * @return True for orthonormal axes and two supported positive radii.
 */
bool ValidEllipse(const SpatialEllipse& e) noexcept {
    const auto x = e.frame_.du_, y = e.frame_.dv_;
    return Admissible(e.frame_.origin_) && e.radii_.x >= 1.e-12 && e.radii_.y >= 1.e-12 &&
           e.radii_.x <= 1.e12 && e.radii_.y <= 1.e12 && std::abs(glm::dot(x, x) - 1.) <= 1.e-12 &&
           std::abs(glm::dot(y, y) - 1.) <= 1.e-12 && std::abs(glm::dot(x, y)) <= 1.e-12;
}

/**
 * @brief Computes a closest point in the nonnegative quadrant by Eberly's scalar equation.
 * @param a Larger radius.
 * @param b Smaller radius.
 * @param x Absolute major-axis coordinate.
 * @param y Absolute minor-axis coordinate.
 * @return Closest coordinates ordered by descending radius.
 */
Range Quadrant(double a, double b, double x, double y) noexcept {
    if (y == 0.) {
        const auto den = (a - b) * (a + b);
        if (a * x < den) {
            const auto c = a * x / den;
            return {a * c, b * std::sqrt(std::max(0., 1. - c * c))};
        }
        return {a, 0.};
    }
    if (x == 0.) {
        return {0., b};
    }
    if (a == b) {
        return (a / std::hypot(x, y)) * Range(x, y);
    }

    /*
     * Bisect in s+1 to keep the denominator of the minor component positive
     * when the projection approaches the major axis from either side.
     */
    const auto ratio = a / b;
    const auto shift = ((a - b) / b) * (ratio + 1.);
    const auto nx = ratio * (x / b), ny = y / b;
    const auto u        = x / a;
    const auto residual = u * u + ny * ny - 1.;
    if (residual == 0.) {
        return {x, y};
    }
    double lo = ny, hi = residual < 0. ? 1. : std::hypot(nx, ny);
    if (ny == 0.) {
        return Quadrant(a, b, x, 0.);
    }
    double c = 0., s = 0.;
    for (unsigned i = 0; i < 1100; ++i) {
        const auto mid = .5 * (lo + hi);
        c              = nx / (shift + mid);
        s              = ny / mid;
        const double g = c * c + s * s - 1.;
        if (g == 0. || mid == lo || mid == hi) {
            break;
        }
        if (g > 0.) {
            lo = mid;
        } else {
            hi = mid;
        }
    }
    return {a * c, b * s};
}

/**
 * @brief Projects a world point to a complete ellipse in its own coordinates.
 * @param e Valid ellipse.
 * @param p Target point.
 * @return Signed coordinates normalized by the two radii.
 */
Range Project(const SpatialEllipse& e, Point p) noexcept {
    const auto delta = p - e.frame_.origin_;
    const auto x = glm::dot(delta, e.frame_.du_), y = glm::dot(delta, e.frame_.dv_);
    const auto a = e.radii_.x, b = e.radii_.y;
    const auto q = a >= b ? Quadrant(a, b, std::abs(x), std::abs(y))
                          : Quadrant(b, a, std::abs(y), std::abs(x));
    return {std::copysign(a >= b ? q.x : q.y, x) / a, std::copysign(a >= b ? q.y : q.x, y) / b};
}

/**
 * @brief Wraps an angle into a specified positive turn.
 * @param t Native angle.
 * @param range Increasing interval of at most a turn.
 * @return Equivalent angle or no value if outside the arc.
 */
std::optional<double> Wrap(double t, Range range) noexcept {
    auto u = std::fmod(t - range.x, kTurn);
    if (u < 0.) {
        u += kTurn;
    }
    const auto slack = 8. * std::numeric_limits<double>::epsilon() * (1. + std::abs(range.x));
    if (u + range.x <= range.y + slack) {
        return std::min(range.y, range.x + u);
    }
    if (kTurn - u <= slack) {
        return range.x;
    }
    return {};
}

/**
 * @brief A pending angular interval and its distance lower bound.
 */
struct Window {
    /**
     * @brief Endpoints and conservative minimum separation.
     */
    double lo_, hi_, lower_;

    /**
     * @brief Prioritizes the smallest lower bound in the open heap.
     * @param other Competing angular interval.
     * @return True if this interval has lower priority.
     */
    bool operator<(const Window& other) const noexcept {
        return lower_ > other.lower_;
    }
};

/**
 * @brief Analytic distance search on one angular interval with bounded subdivision.
 */
class ArcSearch {
public:

    /**
     * @brief Caches the coordinate vectors and a simultaneous speed and acceleration bound.
     * @param e Source ellipse.
     * @param range Increasing angles.
     * @param cancelled Optional cancellation predicate.
     * @param limit Maximum number of bisections.
     */
    ArcSearch(
        const SpatialEllipse&        e,
        Range                        range,
        const std::function<bool()>& cancelled,
        std::size_t                  limit)
        : center_(e.frame_.origin_),
          u_(e.frame_.du_ * e.radii_.x),
          v_(e.frame_.dv_ * e.radii_.y),
          speed_(std::hypot(e.radii_.x, e.radii_.y)),
          range_(range),
          cancelled_(cancelled),
          limit_(limit) {
    }

    /**
     * @brief Evaluates one native ellipse point.
     * @param t Angle in radians.
     * @return World-space point.
     */
    Point At(double t) const noexcept {
        return center_ + u_ * std::cos(t) + v_ * std::sin(t);
    }

    /**
     * @brief Returns a closed-form closest pair when its native angle belongs to the arc.
     * @param direction Cosine and sine coordinates.
     * @param project Closest-point map on the target.
     * @return Nearest pair, or no value if angular search remains necessary.
     */
    std::optional<EllipseContact> Direct(Range direction, const auto& project) const {
        const auto t = Wrap(std::atan2(direction.y, direction.x), range_);
        if (!t) {
            return {};
        }
        const auto p = At(*t), q = project(p);
        return EllipseContact{p, q, *t, glm::distance(p, q), 0., true};
    }

    /**
     * @brief Measures the distance to an infinite plane using its sinusoidal signed distance.
     * @param point Point on the plane.
     * @param normal Unit normal.
     * @return Nearest pair or no value on cancellation.
     */
    std::optional<EllipseContact> Plane(Point point, Point normal) const {
        const auto  project = [&](Point p) { return p - normal * glm::dot(p - point, normal); };
        const auto  h       = glm::dot(center_ - point, normal);
        const Range phase(glm::dot(u_, normal), glm::dot(v_, normal));
        const auto  radius = std::hypot(phase.x, phase.y);
        if (radius == 0.) {
            const auto p = At(range_.x), q = project(p);
            return EllipseContact{p, q, range_.x, glm::distance(p, q), 0., true};
        }

        const auto c    = std::clamp(-h / radius, -1., 1.);
        const auto s    = std::sqrt(std::max(0., 1. - c * c));
        const auto base = phase / radius;
        const auto perp = Range(-base.y, base.x);
        if (const auto first = Direct(c * base + s * perp, project)) {
            return first;
        }
        if (s > 0.) {
            if (const auto second = Direct(c * base - s * perp, project)) {
                return second;
            }
        }
        return Search(project, [](Point, Point) { return 0.; });
    }

    /**
     * @brief Bounds unresolved distances using both Lipschitz speed and a supporting half-space.
     * @param project Nearest point on the target for a supplied world point.
     * @param excess Target support beyond its nearest point in a supplied unit direction.
     * @return Closest pair with residual bound or no value on cancellation.
     */
    std::optional<EllipseContact> Search(const auto& project, const auto& excess) const {
        if (cancelled_ && cancelled_()) {
            return {};
        }
        const auto tolerance = 1.e-9 * speed_;
        const auto count =
            std::clamp(unsigned(std::ceil(64. * (range_.y - range_.x) / kTurn)), 1u, 64u);
        const auto step     = (range_.y - range_.x) / count;
        auto       distance = [&](double t) {
            const auto p = At(t);
            return glm::distance(p, project(p));
        };
        double     t = range_.x, best = distance(t), width = step;
        const auto last = distance(range_.y);
        if (last < best) {
            t    = range_.y;
            best = last;
        }

        std::priority_queue<Window> heap;
        double                      floor = best;
        const auto                  visit = [&](double a, double b) {
            const auto m = std::midpoint(a, b), c = std::cos(m), s = std::sin(m);
            const auto p = center_ + c * u_ + s * v_, q = project(p);
            const auto d = glm::distance(p, q);
            if (d < best) {
                t     = m;
                best  = d;
                width = b - a;
            }

            /*
             * Project the whole arc onto the separation direction at the midpoint.
             * Its linear term is known and its second derivative is bounded by speed_.
             * Subtract the target's support in this direction, even for a concave arc.
             */
            const auto half  = std::max(m - a, b - m);
            double     lower = d - speed_ * half;
            if (d > 0.) {
                const auto n = (p - q) / d, tangent = c * v_ - s * u_;
                const auto variation = half * (std::abs(glm::dot(tangent, n)) + .5 * speed_ * half);
                lower = std::max(lower, d - variation - std::max(0., excess(n, q)));
            }
            const auto noise = 64. * std::numeric_limits<double>::epsilon() *
                               (speed_ + d + glm::length(center_) + glm::length(q));
            lower = std::max(0., lower - noise);
            if (lower < best - tolerance && a < m && m < b) {
                heap.push({a, b, lower});
            } else {
                floor = std::min(floor, lower);
            }
        };
        for (unsigned i = 0; i < count; ++i) {
            visit(range_.x + i * step, i + 1 == count ? range_.y : range_.x + (i + 1) * step);
        }
        for (std::size_t splits = 0; !heap.empty() && splits < limit_; ++splits) {
            const auto next = heap.top();
            if (best - next.lower_ <= tolerance) {
                break;
            }
            if (splits % 1024 == 1023 && cancelled_ && cancelled_()) {
                return {};
            }
            heap.pop();
            const auto middle = std::midpoint(next.lo_, next.hi_);
            visit(next.lo_, middle);
            visit(middle, next.hi_);
        }
        if (!heap.empty()) {
            floor = std::min(floor, heap.top().lower_);
        }

        /*
         * A linear lower bound may subdivide beyond the point where comparing
         * squared distances can resolve the minimizer. Bracket its slope instead.
         */
        width          = std::max(width, 64. * std::sqrt(std::numeric_limits<double>::epsilon()));
        double       a = std::max(t - width, range_.x), b = std::min(t + width, range_.y);
        const double roundoff = std::min(
            .01 * tolerance,
            16. * std::numeric_limits<double>::epsilon() * (speed_ + best + glm::length(center_)));

        /*
         * At a smooth minimum the separation is perpendicular to the ellipse tangent.
         * Solve that equation before differences of distances round away. Keep the
         * golden search for endpoints and for changes of nearest target branch.
         */
        const auto slope = [&](double parameter) {
            const auto c = std::cos(parameter), s = std::sin(parameter);
            const auto p = center_ + c * u_ + s * v_;
            return glm::dot(p - project(p), c * v_ - s * u_);
        };
        double       left = a, right = b, low = slope(a), high = slope(b);
        const double flat = 16. * std::numeric_limits<double>::epsilon() * speed_ *
                            (speed_ + best + glm::length(center_));
        bool polished = false;
        if (low < 0. && high > 0.) {
            for (unsigned i = 0; i < 40; ++i) {
                const double mid = i % 4 == 3 ? std::midpoint(left, right)
                                              : std::lerp(left, right, -low / (high - low));
                const double m   = slope(mid);
                if (mid <= left || mid >= right || std::abs(m) <= flat || right - left < 1.e-14) {
                    if (distance(mid) <= best + roundoff) {
                        t        = mid;
                        polished = true;
                    }
                    break;
                }
                if (m < 0.) {
                    left = mid;
                    low  = m;
                } else {
                    right = mid;
                    high  = m;
                }
            }
        }
        if (!polished) {
            constexpr double kRatio = std::numbers::phi - 1.;
            double           x = b - kRatio * (b - a), y = a + kRatio * (b - a), fx = distance(x),
                   fy = distance(y);
            for (unsigned i = 0; i < 100 && x < y; ++i) {
                if (fx <= fy) {
                    b  = y;
                    y  = x;
                    fy = fx;
                    x  = b - kRatio * (b - a);
                    fx = distance(x);
                } else {
                    a  = x;
                    x  = y;
                    fx = fy;
                    y  = a + kRatio * (b - a);
                    fy = distance(y);
                }
            }
            /*
             * Preserve an exact trim endpoint if the one-sided derivative points
             * uphill and the apparent improvement is below the evaluation noise.
             */
            const bool endpoint =
                (t == range_.x && slope(t) >= 0.) || (t == range_.y && slope(t) <= 0.);
            if (std::min(fx, fy) < best - (endpoint ? roundoff : 0.)) {
                t = fx <= fy ? x : y;
            }
        }
        const auto p = At(t), q = project(p);
        const auto d = glm::distance(p, q), gap = std::max(0., d - floor);
        if (!Detail::Finite(p) || !Detail::Finite(q) || !std::isfinite(d)) {
            return {};
        }
        return EllipseContact{p, q, t, d, gap, gap <= tolerance};
    }

private:

    /**
     * @brief Cached frame with scaled coordinate vectors.
     */
    Point center_, u_, v_;

    /**
     * @brief Frobenius bound on both speed and acceleration.
     */
    double speed_;

    /**
     * @brief Search limits in radians.
     */
    Range range_;

    /**
     * @brief Optional external stop request.
     */
    const std::function<bool()>& cancelled_;

    /**
     * @brief Maximum subdivisions.
     */
    std::size_t limit_;
};
}

/**
 * @brief Measures the closest pair on at most one positive turn of an ellipse or circle.
 * @param ellipse Orthonormal frame and semiaxis lengths.
 * @param range Increasing native angles in radians.
 * @param target Closed target set in world space.
 * @param cancelled Optional polling callback invoked during subdivision.
 * @param maxSplits Upper limit on subdivisions, at most 400000.
 * @return Closest pair with certification status or no value on cancellation or invalid data.
 */
std::optional<EllipseContact> EllipseClosest(
    const SpatialEllipse&        ellipse,
    glm::dvec2                   range,
    const EllipseTarget&         target,
    const std::function<bool()>& cancelled,
    std::size_t                  maxSplits) {
    if (!ValidEllipse(ellipse) || !(range.x < range.y) || maxSplits > 400000 ||
        std::max(std::abs(range.x), std::abs(range.y)) > 1.e12 ||
        range.y - range.x >
            kTurn + 1.e-12 * (1. + std::max(std::abs(range.x), std::abs(range.y)))) {
        return {};
    }
    range.y = std::min(range.y, range.x + kTurn);
    const ArcSearch search(ellipse, range, cancelled, maxSplits);
    const auto      convex = [](Point, Point) { return 0.; };
    if (const auto* p = std::get_if<Point>(&target)) {
        if (!Admissible(*p)) {
            return {};
        }
        const auto project = [p](Point) { return *p; };
        if (const auto direct = search.Direct(Project(ellipse, *p), project)) {
            return direct;
        }
        return search.Search(project, convex);
    }
    if (const auto* line = std::get_if<SpatialLine>(&target)) {
        const auto a = line->front(), b = line->back();
        if (!Admissible(a) || !Admissible(b)) {
            return {};
        }
        const auto v    = b - a;
        const auto norm = glm::dot(v, v);
        return search.Search(
            [&](Point p) {
                return norm > 0. ? a + v * std::clamp(glm::dot(p - a, v) / norm, 0., 1.) : a;
            },
            [&](Point n, Point q) { return std::max(glm::dot(n, a - q), glm::dot(n, b - q)); });
    }
    if (const auto* plane = std::get_if<PlaneForm>(&target)) {
        const auto normal = UnitDirection(glm::cross(plane->du_, plane->dv_));
        if (!normal || !Admissible(plane->origin_)) {
            return {};
        }
        return search.Plane(plane->origin_, *normal);
    }
    if (const auto* other = std::get_if<SpatialEllipse>(&target)) {
        if (!ValidEllipse(*other)) {
            return {};
        }
        const auto center = other->frame_.origin_;
        const auto u = other->frame_.du_ * other->radii_.x, v = other->frame_.dv_ * other->radii_.y;
        return search.Search(
            [&](Point p) {
                const auto xy = Project(*other, p);
                return center + xy.x * u + xy.y * v;
            },
            [&](Point n, Point q) {
                return glm::dot(n, center - q) + std::hypot(glm::dot(n, u), glm::dot(n, v));
            });
    }

    const auto& arc    = std::get<SpatialArc>(target);
    const auto  normal = UnitDirection(arc.axis_);
    const auto  angle  = arc.end_ - arc.start_;
    if (!normal || !Admissible(arc.center_) || !Admissible(arc.reference_) ||
        !(arc.radius_ >= 0. && arc.radius_ <= 1.e12 && angle > 0. && angle <= kTurn + 1.e-12)) {
        return {};
    }
    const auto transverse = glm::cross(*normal, arc.reference_);
    if (glm::length(transverse) <= 1.e-12 * glm::length(arc.reference_)) {
        return {};
    }
    const auto x = UnitDirection(glm::cross(transverse, *normal));
    if (!x) {
        return {};
    }
    const auto y = glm::cross(*normal, *x);
    const auto u = std::cos(arc.start_) * *x + std::sin(arc.start_) * y, v = glm::cross(*normal, u);
    const auto a = arc.center_ + arc.radius_ * u;
    const auto b = arc.center_ + arc.radius_ * (std::cos(angle) * u + std::sin(angle) * v);
    return search.Search(
        [&](Point p) {
            const auto w = p - arc.center_;
            const auto h = glm::dot(w, u), k = glm::dot(w, v);
            const auto radius = std::hypot(h, k);
            if (radius == 0.) {
                return a;
            }
            const auto phi = std::atan2(k, h);
            if ((phi < 0. ? phi + kTurn : phi) <= angle) {
                return arc.center_ + arc.radius_ * ((h / radius) * u + (k / radius) * v);
            }
            return glm::distance(p, a) < glm::distance(p, b) ? a : b;
        },
        [&](Point n, Point q) {
            const auto h = glm::dot(n, u), k = glm::dot(n, v);
            const auto phi = std::atan2(k, h);
            if ((phi < 0. ? phi + kTurn : phi) <= angle) {
                return glm::dot(n, arc.center_ - q) + arc.radius_ * std::hypot(h, k);
            }
            return std::max(glm::dot(n, a - q), glm::dot(n, b - q));
        });
}

}
