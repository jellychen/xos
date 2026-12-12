/**
 * @file curve-contact.cc
 * @brief Isolate line contacts in Bernstein form and align coincident subarcs.
 */

#include "curve-contact.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <numeric>

namespace XOS::Picasso::Detail::Bezier {

namespace {

/**
 * @brief Evaluate the projection of a cubic on a scalar axis.
 * @param values Signed control distances.
 * @param t Parameter in the unit interval.
 * @return Projected value and derivative.
 */
std::pair<double, double> Sample(const std::array<double, 4>& values, double t) noexcept {
    const auto [a, b, c, d] = values;
    const double ab = a + (b - a) * t, bc = b + (c - b) * t, cd = c + (d - c) * t;
    const double u = ab + (bc - ab) * t, v = bc + (cd - bc) * t;
    return {u + (v - u) * t, 3 * (v - u)};
}

/**
 * @brief Isolate a root between two opposite signs on a monotone interval.
 * @param values Signed control distances.
 * @param lo Lower bracket.
 * @param hi Upper bracket.
 * @param a Value at the lower endpoint.
 * @param b Value at the upper endpoint.
 * @return Parameter of the crossing.
 */
double
Root(const std::array<double, 4>& values, double lo, double hi, double a, double b) noexcept {
    double t = std::lerp(lo, hi, a / (a - b));
    for (int step = 0; step < 64; ++step) {
        const auto [value, slope] = Sample(values, t);
        if (value == 0) {
            return t;
        }
        if ((value > 0) == (a > 0)) {
            lo = t;
        } else {
            hi = t;
        }
        const double next = slope == 0 ? lo : t - value / slope;
        if (next == t && slope != 0) {
            return t;
        }
        const double middle = std::midpoint(lo, hi);
        if (middle == lo || middle == hi) {
            return middle;
        }
        t = step < 10 && next > lo && next < hi ? next : middle;
    }
    return t;
}

/**
 * @brief Invert one coordinate on a monotone cubic.
 * @param curve Input span.
 * @param xAxis Select horizontal coordinates.
 * @param position Coordinate within the endpoint interval.
 * @return Local parameter.
 */
double Parameter(const Segment& curve, bool xAxis, double position) noexcept {
    const double start = Axis(curve.start_, xAxis) - position;
    const double end   = Axis(curve.end_, xAxis) - position;
    if (start == 0 || end == 0) {
        return start == 0 ? 0 : 1;
    }
    return Root(
        {start, Axis(curve.first_, xAxis) - position, Axis(curve.second_, xAxis) - position, end},
        0,
        1,
        start,
        end);
}

/**
 * @brief Trim and orient a curve from one projected endpoint to another.
 * @param curve Monotone cubic.
 * @param a Parameter of the lower projected coordinate.
 * @param b Parameter of the upper projected coordinate.
 * @return Common-axis control polygon.
 */
Segment OrientedPart(const Segment& curve, double a, double b) noexcept {
    if (a < b) {
        return Trim(curve, a, b);
    }
    const auto part = Trim(curve, b, a);
    return {part.end_, part.second_, part.first_, part.start_, true};
}

/**
 * @brief Visit the isolated zeros of a scalar cubic in Bernstein form.
 * @param values Signed control distances.
 * @param push Receives each root in increasing order.
 */
void VisitRoots(const std::array<double, 4>& values, const auto& push) {
    const auto [low, high] = std::minmax_element(values.begin(), values.end());
    if (*low > 0 || *high < 0) {
        return;
    }

    /*
     * Convex hull rejection leaves at most three monotone intervals. Testing
     * their shared extrema separately also captures a tangency with no sign change.
     */
    const Segment projection{
        {values[0], 0},
        {values[1], 0},
        {values[2], 0},
        {values[3], 0},
        true
    };
    std::array<double, 4> cuts{};
    const auto            count = MonotoneParts(projection, true, cuts);
    const double error    = std::max(-*low, *high) * 32 * std::numeric_limits<double>::epsilon();
    double       previous = 0;
    for (size_t i = 0; i < count; ++i) {
        const auto t = cuts[i];
        double value = i == 0 ? values[0] : i + 1 == count ? values[3] : Sample(values, t).first;
        if (std::abs(value) <= error) {
            value = 0;
            push(t);
        } else if (previous != 0 && (previous > 0) != (value > 0)) {
            push(Root(values, cuts[i - 1], t, previous, value));
        }
        previous = value;
    }
}

}

/**
 * @brief Project onto the line normal and split at derivative roots before sign tests.
 * @param curve Nonlinear cubic.
 * @param line Finite segment.
 * @param cubicCuts Output curve parameters.
 * @param lineCuts Output line parameters.
 * @throws std::bad_alloc On parameter storage growth.
 */
void CutLine(
    const Segment&       curve,
    const Segment&       line,
    std::vector<double>& cubicCuts,
    std::vector<double>& lineCuts) {
    const auto       p = line.start_, q = line.end_;
    const double     dx = q.x_ - p.x_, dy = q.y_ - p.y_;
    const auto       distance = [&](Point v) { return dx * (v.y_ - p.y_) - dy * (v.x_ - p.x_); };
    const std::array values{
        distance(curve.start_),
        distance(curve.first_),
        distance(curve.second_),
        distance(curve.end_)};
    const auto push = [&](double t) {
        const auto   pt = Split(curve, t).first.end_;
        const double u  = std::abs(dx) > std::abs(dy) ? (pt.x_ - p.x_) / dx : (pt.y_ - p.y_) / dy;
        constexpr double margin = 64 * std::numeric_limits<double>::epsilon();
        if (u >= -margin && u <= 1 + margin) {
            /*
             * A contact at the start of a monotone span may be a true
             * junction at an extremum. Preserve it for reconstruction.
             */
            if (t < 1 && (t > 0 || (u > 0 && u < 1))) {
                cubicCuts.push_back(t);
            }
            if (u > 0 && u < 1) {
                lineCuts.push_back(u);
            }
        }
    };
    VisitRoots(values, push);
}

/**
 * @brief Reduce two curves with identical monotone projection to a scalar cubic.
 * @param a Original polynomial of the first span.
 * @param b Original polynomial of the second span.
 * @param first First source parameter range.
 * @param second Second source parameter range.
 * @param left Output cut parameters on the first span.
 * @param right Output cut parameters on the second span.
 * @return True when the common projection resolves all contacts.
 * @throws std::bad_alloc On parameter storage growth.
 */
bool CutAligned(
    const Segment&            a,
    const Segment&            b,
    std::pair<double, double> first,
    std::pair<double, double> second,
    std::vector<double>&      left,
    std::vector<double>&      right) {
    for (bool xAxis : {true, false}) {
        const double start = Axis(a.start_, xAxis), end = Axis(a.end_, xAxis);
        if (start == end) {
            continue;
        }
        const bool  reverse = start == Axis(b.end_, xAxis);
        const Point p = reverse ? b.end_ : b.start_, q = reverse ? b.second_ : b.first_,
                    r = reverse ? b.first_ : b.second_, s = reverse ? b.start_ : b.end_;
        if (start != Axis(p, xAxis) || end != Axis(s, xAxis)) {
            continue;
        }
        const double c = Axis(a.first_, xAxis), d = Axis(a.second_, xAxis);
        if (c != Axis(q, xAxis) || d != Axis(r, xAxis) ||
            !(start < end ? start <= c && c <= d && d <= end : start >= c && c >= d && d >= end)) {
            continue;
        }
        /*
         * Monotonicity forces equal parameters at each contact, even if
         * the independent extrema on the other axis split the spans differently.
         */
        const auto delta = [&](Point u, Point v) { return Axis(u, !xAxis) - Axis(v, !xAxis); };
        const std::array offsets{
            delta(a.start_, p), delta(a.first_, q), delta(a.second_, r), delta(a.end_, s)};
        if (offsets == std::array<double, 4>{}) {
            return false;
        }
        VisitRoots(offsets, [&](double t) {
            const double v = reverse ? 1 - t : t;
            if (t < first.first || t > first.second || v < second.first || v > second.second) {
                return;
            }
            if (t > first.first && t < first.second) {
                left.push_back((t - first.first) / (first.second - first.first));
            }
            if (v > second.first && v < second.second) {
                right.push_back((v - second.first) / (second.second - second.first));
            }
        });
        return true;
    }
    return false;
}

/**
 * @brief Intersect two elevated quadratic spans by eliminating the first parameter.
 * @param a First quadratic in cubic form.
 * @param b Second quadratic in cubic form.
 * @param left Output parameters on the first span.
 * @param right Output parameters on the second span.
 * @param epsilon Coordinate error bound.
 * @return False for ill-conditioned or coincident polynomials requiring subdivision.
 * @throws std::bad_alloc On parameter storage growth.
 */
bool CutQuadratics(
    const Segment&       a,
    const Segment&       b,
    std::vector<double>& left,
    std::vector<double>& right,
    double               epsilon) {
    /*
     * In the affine frame A(s) = P + U*s + V*s², a point on B has
     * coordinates X(t),Y(t). It lies on A exactly when X(t)² = Y(t)
     * and s = X(t) lies in the first interval.
     */
    const auto delta  = [](Point p, Point q) { return Point{p.x_ - q.x_, p.y_ - q.y_}; };
    const auto cross  = [](Point p, Point q) { return p.x_ * q.y_ - p.y_ * q.x_; };
    const auto linear = [](const Segment& e) {
        return Point{3 * (e.first_.x_ - e.start_.x_), 3 * (e.first_.y_ - e.start_.y_)};
    };
    const Point  u = linear(a), v = delta(delta(a.end_, a.start_), u);
    const double det = cross(u, v);
    if (std::abs(det) <= 1e-8 * (u.x_ * u.x_ + u.y_ * u.y_ + v.x_ * v.x_ + v.y_ * v.y_)) {
        return false;
    }
    const auto   frame = [&](Point p) { return Point{cross(p, v) / det, cross(u, p) / det}; };
    const auto   p     = frame(delta(b.start_, a.start_));
    const auto   q     = frame(linear(b));
    const auto   r     = frame(delta(delta(b.end_, b.start_), linear(b)));
    const double a0 = p.x_ * p.x_ - p.y_, a1 = 2 * p.x_ * q.x_ - q.y_;
    const double a2 = q.x_ * q.x_ + 2 * p.x_ * r.x_ - r.y_, a3 = 2 * q.x_ * r.x_, a4 = r.x_ * r.x_;
    const double scale = std::abs(a0) + std::abs(a1) + std::abs(a2) + std::abs(a3) + std::abs(a4);
    constexpr double margin = 128 * std::numeric_limits<double>::epsilon();
    const double     error  = margin * std::max(1., scale);
    if (scale <= error || scale > 1e8) {
        return false;
    }
    const auto value = [&](double t) { return (((a4 * t + a3) * t + a2) * t + a1) * t + a0; };
    /*
     * The derivative is a cubic. Its roots partition the quartic into monotone
     * intervals and expose double roots without relying on a sign change.
     */
    std::array<double, 5> knots{};
    size_t                count = 1;
    VisitRoots(
        {a1, a1 + 2 * a2 / 3, a1 + 4 * a2 / 3 + a3, a1 + 2 * a2 + 3 * a3 + 4 * a4}, [&](double t) {
            if (t > 0 && t < 1) {
                knots[count++] = t;
            }
        });
    knots[count++]      = 1;
    const auto leftSize = left.size(), rightSize = right.size();
    double     previous = 0;
    for (size_t i = 0; i < count; ++i) {
        double t = knots[i], f = value(t);
        if (std::abs(f) <= error) {
            f = 0;
        } else if (previous != 0 && (previous > 0) != (f > 0)) {
            double lo = knots[i - 1], hi = t;
            for (int step = 0; step < 56; ++step) {
                t              = std::midpoint(lo, hi);
                const double z = value(t);
                if (z == 0 || t == lo || t == hi) {
                    break;
                }
                if ((z > 0) == (previous > 0)) {
                    lo = t;
                } else {
                    hi = t;
                }
            }
        } else {
            previous = f;
            continue;
        }
        previous = f;
        double s = (r.x_ * t + q.x_) * t + p.x_;
        if (s < -margin || s > 1 + margin) {
            continue;
        }
        s             = std::clamp(s, 0., 1.);
        const Point d = delta(Split(a, s).first.end_, Split(b, t).first.end_);
        if (std::max(std::abs(d.x_), std::abs(d.y_)) > 16 * epsilon) {
            left.resize(leftSize);
            right.resize(rightSize);
            return false;
        }
        if (s < 1) {
            left.push_back(s);
        }
        if (t < 1) {
            right.push_back(t);
        }
    }
    return true;
}

/**
 * @brief Project onto the longer common extent and verify both parameterizations.
 * @param first First monotone cubic.
 * @param second Second monotone cubic.
 * @param left First cut list.
 * @param right Second cut list.
 * @param epsilon Maximum matching error.
 * @return True for a shared polynomial over a nonzero interval.
 * @throws std::bad_alloc On parameter storage growth.
 */
bool CutSharedArc(
    const Segment&       first,
    const Segment&       second,
    std::vector<double>& left,
    std::vector<double>& right,
    double               epsilon) {
    /*
     * Affine reparameterization scales the leading vector by a scalar cube.
     * Reject unrelated curves cheaply, allowing for cancellation on short spans.
     */
    const auto leading = [](const Segment& s) {
        return Point{
            s.end_.x_ - s.start_.x_ + 3 * (s.first_.x_ - s.second_.x_),
            s.end_.y_ - s.start_.y_ + 3 * (s.first_.y_ - s.second_.y_)};
    };
    const Point u = leading(first), v = leading(second);
    if (std::abs(u.x_ * v.y_ - u.y_ * v.x_) >
        epsilon * (std::abs(u.x_) + std::abs(u.y_) + std::abs(v.x_) + std::abs(v.y_))) {
        return false;
    }
    const auto extent = [&](bool xAxis) {
        const auto [a, b] = std::minmax({Axis(first.start_, xAxis), Axis(first.end_, xAxis)});
        const auto [c, d] = std::minmax({Axis(second.start_, xAxis), Axis(second.end_, xAxis)});
        return std::pair{std::max(a, c), std::min(b, d)};
    };
    const auto x = extent(true), y = extent(false);
    const bool xAxis    = x.second - x.first >= y.second - y.first;
    const auto [lo, hi] = xAxis ? x : y;
    if (hi - lo <= epsilon * 64) {
        return false;
    }
    const double a = Parameter(first, xAxis, lo), b = Parameter(first, xAxis, hi);
    const double c = Parameter(second, xAxis, lo), d = Parameter(second, xAxis, hi);
    if (a == b || c == d) {
        return false;
    }
    const auto f = OrientedPart(first, a, b), g = OrientedPart(second, c, d);
    const auto near = [&](Point m, Point n) {
        return std::abs(m.x_ - n.x_) <= epsilon && std::abs(m.y_ - n.y_) <= epsilon;
    };
    if (!near(f.start_, g.start_) || !near(f.end_, g.end_) || !near(f.first_, g.first_) ||
        !near(f.second_, g.second_)) {
        return false;
    }
    for (double t : {a, b}) {
        if (t > 0 && t < 1) {
            left.push_back(t);
        }
    }
    for (double t : {c, d}) {
        if (t > 0 && t < 1) {
            right.push_back(t);
        }
    }
    return true;
}

}
