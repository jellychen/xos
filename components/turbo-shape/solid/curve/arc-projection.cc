/**
 * @file arc-projection.cc
 * @brief Recognizes quadratic arcs and converts polar drops back to spline parameters.
 * @details C++20 adaptation of NVIDIA USD BRep v1.0.1 SMLib. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "arc-projection.h"

#include "local-extremum.h"
#include "solid/query/vector-angle.h"

#include <numbers>

namespace XOS::TS::Solid::Detail {

namespace {
using Point          = glm::dvec3;
constexpr double kPi = std::numbers::pi, kDegrees = 180. / kPi, kZero = 1.e-12, kAngle = 1.e-4;

/**
 * @brief Computes the Cartesian threshold used by the analytic curve tests.
 * @param p Model point.
 * @return Scaled numerical zero.
 */
double Threshold(Point p) noexcept {
    return kZero * (1. + std::max({std::abs(p.x), std::abs(p.y), std::abs(p.z)}));
}

/**
 * @brief Local coordinate system of an oriented arc.
 */
struct Frame {
    /**
     * @brief Unit axes in right-handed order.
     */
    Point x_, y_, z_;

    /**
     * @brief Constructs the orientation from two noncollinear radii or chords.
     * @param a Reference direction.
     * @param b In-plane hint.
     * @return True for usable axes.
     */
    bool Set(Point a, Point b) noexcept {
        const double length = glm::length(a);
        if (length < kZero) {
            return false;
        }
        x_                  = a / length;
        const auto   cross  = glm::cross(x_, b);
        const double height = glm::length(cross);
        if (height <= kZero) {
            return false;
        }
        z_            = cross / height;
        const auto up = glm::cross(z_, x_);
        y_            = up / glm::length(up);
        return true;
    }

    /**
     * @brief Projects into the plane before measuring the oriented angle.
     * @param vector Vector from the center.
     * @return Signed radians.
     */
    double Angle(Point vector) const noexcept {
        const auto a = glm::cross(glm::cross(z_, x_), z_);
        const auto b = glm::cross(glm::cross(z_, vector), z_);
        if (glm::dot(b, b) < 1.e-22) {
            return 0.;
        }
        const double angle = VectorAngle(a, b);
        return glm::dot(glm::cross(a, b), z_) < 0. ? -angle : angle;
    }
};

/**
 * @brief Tests the circle through parameters zero, 45 percent and 90 percent of the domain.
 */
struct Arc {
    /**
     * @brief Recovered center and start frame.
     */
    Point center_;
    Frame axes_;
    /**
     * @brief Sample-averaged radius and positive sweep in degrees.
     */
    double radius_, sweep_;

    /**
     * @brief Solves the two planar perpendicular bisectors and checks 20 radii.
     * @param curve Quadratic spline.
     * @return True when the arc test passes.
     */
    bool Fit(const Curve& curve) noexcept {
        const auto domain = curve.Space().Range();
        const auto at     = [&](double f) {
            return curve.Point(f == 1. ? domain.y : domain.x + f * (domain.y - domain.x));
        };
        const auto a = at(0.), b = at(.45), c = at(.9), test = at(.456789);
        if (!a || !b || !c || !test || !axes_.Set(*b - *a, *c - *a)) {
            return false;
        }
        const auto project = [&](Point p) {
            return glm::dvec2{glm::dot(axes_.x_, p - *a), glm::dot(axes_.y_, p - *a)};
        };
        const auto   u = project(*b), v = project(*c);
        const double eps = 1.e-6 * (1. + std::max(std::abs(v.x), std::abs(v.y)));
        if (glm::length(u) < eps || glm::length(v) < eps || glm::distance(u, v) < eps ||
            glm::length(u - v * (glm::dot(u, v) / glm::dot(v, v))) < 2. * kZero * glm::dot(v, v)) {
            return false;
        }
        const auto   row = -2. * u, next = 2. * (u - v);
        const double p = -glm::dot(u, u), q = glm::dot(u, u) - glm::dot(v, v);
        const double det = row.x * next.y - next.x * row.y;
        const double x = p * next.y - q * row.y, y = row.x * q - next.x * p;
        if (det == 0. || std::abs(det) < std::max(std::abs(x), std::abs(y)) * kZero) {
            return false;
        }
        center_             = *a + (x / det) * axes_.x_ + (y / det) * axes_.y_;
        const double radius = glm::distance(center_, *a), tol = Threshold(*test);
        if (radius > (glm::distance(*a, *b) + glm::distance(*b, *c)) / 1.e-6) {
            return false;
        }
        radius_ = radius;
        Point last{};
        for (unsigned i = 1; i < 20; ++i) {
            const auto point = at(double(i) / 19.);
            if (!point) {
                return false;
            }
            const double r = glm::distance(*point, center_);
            if (std::abs(r - radius) > tol ||
                std::abs(glm::dot(*point - center_, axes_.z_)) > tol) {
                return false;
            }
            last = *point;
            radius_ += r;
        }
        radius_ /= 20.;
        if (!axes_.Set(*a - center_, *b - center_)) {
            return false;
        }
        sweep_ = axes_.Angle(last - center_) * 180. / kPi;
        if (std::abs(sweep_) < 1.e-6) {
            sweep_ = 360.;
        } else if (sweep_ < 0.) {
            sweep_ += 360.;
        }
        const auto normal = glm::cross(axes_.x_, axes_.y_);
        axes_.z_          = normal / glm::length(normal);
        return true;
    }

    /**
     * @brief Converts one angular interval to its rational quadratic span.
     * @param lo Start in degrees.
     * @param hi End in degrees.
     * @param angle Clamped query angle in degrees.
     * @return Normalized root in the span.
     */
    static std::optional<double> Root(double lo, double hi, double angle) noexcept {
        if (std::abs(angle - lo) <= kAngle) {
            return 0.;
        }
        if (std::abs(angle - hi) <= kAngle) {
            return 1.;
        }
        const double theta = (hi - lo) / 2. * kPi / 180.;
        const double u = std::cos((angle - lo) * kPi / 180.), v = std::cos(theta);
        const double a   = 2. * u * (1. - v) - 1. + 2. * v - std::cos(2. * theta);
        const double b   = 2. * u * (-1. + v) + 2. - 2. * v;
        const double det = b * b - 4. * a * (u - 1.);
        if (det < 0. || a == 0.) {
            return {};
        }
        const double disc = std::sqrt(det);
        for (double root : {(-b + disc) / (2. * a), (-b - disc) / (2. * a)}) {
            if (root >= 0. && root <= 1.) {
                return root;
            }
        }
        return {};
    }

    /**
     * @brief Resolves the polar span and refines an inexact conversion by point inversion.
     * @param curve Quadratic spline.
     * @param angle Arc position in degrees.
     * @return Native parameter if the polar conversion succeeds.
     */
    std::optional<double> Parameter(const Curve& curve, double angle) const noexcept {
        const auto domain = curve.Space().Range();
        double     a = domain.x, lo = 0.;
        for (double b : curve.Space().Knots()) {
            if (b == a) {
                continue;
            }
            double hi = sweep_;
            if (b != domain.y) {
                const auto point = curve.Point(b);
                if (!point) {
                    return {};
                }
                const auto offset = *point - center_;
                double     rad = std::atan2(glm::dot(offset, axes_.y_), glm::dot(offset, axes_.x_));
                if (rad < 0.) {
                    rad += 2. * kPi;
                }
                hi = rad * kDegrees;
            }
            if (hi <= lo) {
                return {};
            }
            if (angle <= hi + kAngle) {
                const auto fraction = Root(lo, hi, angle);
                if (!fraction) {
                    return {};
                }
                const double t     = *fraction == 1. ? b : (b - a) * *fraction + a;
                const auto   point = curve.Point(t);
                if (!point) {
                    return {};
                }
                const double rad  = angle * kPi / 180.;
                const Point  goal = center_ + radius_ * std::cos(rad) * axes_.x_ +
                                   radius_ * std::sin(rad) * axes_.y_;
                if (glm::distance(*point, goal) < Threshold(*point)) {
                    return t;
                }
                const auto evaluate = [&](double u,
                                          bool   left) -> std::optional<std::array<Point, 3>> {
                    const auto jet = curve.Jet(u, 1, left);
                    if (!jet) {
                        return {};
                    }
                    return std::array{(*jet)[0], (*jet)[1], Point{}};
                };
                const auto singular = [] { return false; };
                return CurveExtremum<decltype(evaluate), decltype(singular), true>(
                           domain, goal, CurveExtremumMode::Normal, evaluate, singular)
                    .Solve(t);
            }
            a  = b;
            lo = hi;
        }
        return {};
    }
};
}

/**
 * @brief Projects on a recognized arc and refines the selected analytic candidate.
 * @param curve Quadratic spline.
 * @param target Cartesian query.
 * @return Analytic result or no value to continue through the general curve cache.
 */
std::optional<CurvePoint> DropArc(const Curve& curve, glm::dvec3 target) {
    Arc arc;
    if (!arc.Fit(curve)) {
        return {};
    }
    /*
     * CreateAnalyticCurve raises each simple interior knot to multiplicity two.
     * Polar inversion and the first distance use that copy. The final local
     * solve and reported position remain on the original parameterization.
     */
    const auto           knots = curve.Space().Knots();
    std::optional<Curve> refined;
    for (std::size_t i = 3; i + 3 < knots.size(); ++i) {
        if (knots[i] != knots[i - 1] && knots[i] != knots[i + 1]) {
            refined = (refined ? *refined : curve).Insert(knots[i]);
            if (!refined) {
                return {};
            }
        }
    }
    const auto&  analytic = refined ? *refined : curve;
    const auto   delta = target - arc.center_, normal = arc.axes_.z_;
    const double radius =
        glm::length(delta - normal * (glm::dot(delta, normal) / glm::dot(normal, normal)));
    std::array<double, 2> angles{0., arc.sweep_};
    unsigned              count = 2;
    if (radius >= Threshold(target)) {
        double rad = arc.axes_.Angle(delta);
        if (rad < kZero) {
            rad = rad > -kZero ? 0. : rad + 2. * kPi;
        }
        const double angle = rad * kDegrees;
        if (arc.sweep_ == 360. && std::min(angle, 360. - angle) <= 1.e-5 / radius * kDegrees) {
            angles[angle < 180. ? 0 : 1] = angle;
        } else {
            angles[0] =
                angle <= arc.sweep_ ? angle : (360. - angle < angle - arc.sweep_ ? 0. : arc.sweep_);
            count = 1;
        }
    }
    std::optional<CurvePoint> best;
    for (unsigned i = 0; i < count; ++i) {
        const auto t = arc.Parameter(analytic, angles[i]);
        if (!t) {
            return {};
        }
        const auto p = analytic.Point(*t);
        if (!p) {
            return {};
        }
        const double d = glm::distance(*p, target);
        if (!std::isfinite(d)) {
            return {};
        }
        if (!best || d < best->distance_) {
            best = CurvePoint{*p, *t, d};
        }
    }
    if (best && best->distance_ > kZero) {
        const auto local = LocalCurvePoint(curve, target, best->parameter_);
        if (local && local->distance_ < best->distance_) {
            return local;
        }
    }
    if (best && refined) {
        const auto point = curve.Point(best->parameter_);
        if (!point) {
            return {};
        }
        best->point_ = *point;
    }
    return best;
}

}
