/**
 * @file curve-operation.cc
 * @brief Isolates intersections on monotone Bézier spans and traces active edges.
 */

#include "curve-operation.h"
#include "curve-contact.h"
#include "curve-segment.h"
#include "path-geometry.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <numbers>
#include <numeric>
#include <span>
#include <tuple>
#include <vector>

namespace XOS::Picasso::Detail {

namespace {

using namespace Bezier;

/**
 * @brief Oriented segment and the local parameters where it meets other pieces.
 */
struct Span {
    /**
     * @brief Monotone line or cubic, in the original coordinate space.
     */
    Segment curve_;

    /**
     * @brief Interior parameters, allocated only on contact and sorted before classification.
     */
    std::vector<double> cuts_{};

    /**
     * @brief Parameter interval on the source cubic, independent of monotone splitting.
     */
    double begin_ = 0, end_ = 1;

    /**
     * @brief One-based source polynomial index, or zero for a line.
     */
    size_t source_ = 0;

    /**
     * @brief Minimum y and x of the unsplit contour for deterministic traversal.
     */
    std::pair<double, double> bounds_{};

    /**
     * @brief True when the exact source polynomial needs only one control.
     */
    bool quadratic_ = false;
};

/**
 * @brief Quantize a shared branch endpoint or a final output coordinate.
 * @param p Double-precision coordinate.
 * @return Vertex in the single-precision path interchange format.
 */
Point OutputPoint(Point p) noexcept {
    return {static_cast<float>(p.x_), static_cast<float>(p.y_)};
}

/**
 * @brief Separate loop branches or changes in signed curvature before intersection.
 * @param curve Input polynomial.
 * @return An interior parameter, or zero when the curve can remain intact.
 */
double BranchCut(const Segment& curve) noexcept {
    const auto [p, q, r, s, cubic] = curve;
    const auto bounded             = [](double a, double b, double c, double d) {
        return std::min(b, c) >= std::min(a, d) && std::max(b, c) <= std::max(a, d);
    };
    if (!cubic || (bounded(p.x_, q.x_, r.x_, s.x_) && bounded(p.y_, q.y_, r.y_, s.y_))) {
        return 0;
    }

    /*
     * Convert to power coefficients. For a double point with parameters u,v,
     * the divided difference vanishes. Its cross products give u+v and uv.
     */
    const Point  c{3 * (q.x_ - p.x_), 3 * (q.y_ - p.y_)};
    const Point  b{3 * (r.x_ - q.x_) - c.x_, 3 * (r.y_ - q.y_) - c.y_};
    const Point  a{s.x_ - p.x_ - b.x_ - c.x_, s.y_ - p.y_ - b.y_ - c.y_};
    const auto   cross = [](Point u, Point v) { return u.x_ * v.y_ - u.y_ * v.x_; };
    const double ab = cross(a, b), ac = cross(a, c), bc = cross(b, c);
    if (ab == 0) {
        const double t = ac == 0 ? 0 : -bc / (3 * ac);
        return t > 0 && t < 1 ? float(t) : 0;
    }
    const double sum        = -ac / ab;
    const double product    = sum * sum - bc / ab;
    const double separation = sum * sum - 4 * product;
    if (separation > 0) {
        const double width = std::sqrt(separation);
        return sum >= width && sum + width <= 2 ? float(0.5 * sum) : 0;
    }

    /*
     * The cross product of velocity and acceleration has roots symmetrically
     * placed around sum/2. Isolate one change of bend, or split between two
     * bends at a stationary point of the squared speed.
     */
    const double radius = std::sqrt(-separation / 3);
    double       lo = (sum - radius) * 0.5, hi = (sum + radius) * 0.5;
    if (lo < 0 || hi > 1) {
        const double t = lo < 0 ? hi : lo;
        return t > 0 && t < 1 ? float(t) : 0;
    }
    const auto slope = [&](double t) {
        const auto term = [t](double x, double y, double z) {
            return ((3 * x * t + 2 * y) * t + z) * (3 * x * t + y);
        };
        return term(a.x_, b.x_, c.x_) + term(a.y_, b.y_, c.y_);
    };
    const bool negative = slope(lo) < 0;
    if (negative == (slope(hi) < 0) && lo != hi) {
        return 0;
    }
    for (int i = 0; i < 42; ++i) {
        const auto t = std::midpoint(lo, hi);
        if ((slope(t) < 0) == negative) {
            lo = t;
        } else {
            hi = t;
        }
    }
    return float(std::midpoint(lo, hi));
}

/**
 * @brief Split at derivative roots so both endpoint projections bound each piece.
 * @param spans Destination in contour order.
 * @param curve Original source edge.
 * @param source One-based index into the immutable source polynomials.
 * @throws std::bad_alloc On span growth.
 */
void Partition(std::vector<Span>& spans, const Segment& curve, size_t source = 0) {
    if (!curve.cubic_) {
        if (!Equal(curve.start_, curve.end_)) {
            spans.push_back({curve});
        }
        return;
    }

    /*
     * Combining both axes also exposes loops within a single cubic.
     */
    std::array<double, 4> x{}, y{};
    const auto            nx = MonotoneParts(curve, true, x);
    const auto            ny = MonotoneParts(curve, false, y);
    std::array<double, 8> cuts{};
    const auto end = std::merge(x.begin(), x.begin() + nx, y.begin(), y.begin() + ny, cuts.begin());
    for (auto it = cuts.begin() + 1; it != end; ++it) {
        if (*it > it[-1]) {
            const auto piece = Trim(curve, it[-1], *it);
            if (!Equal(piece.start_, piece.end_)) {
                spans.push_back({piece, {}, it[-1], *it, source});
            }
        }
    }
}

/**
 * @brief Read every contour, closing open paths for fill operations.
 * @param path User commands.
 * @param sources Reversible cubic segments shared by the monotone pieces.
 * @return Monotone pieces in traversal order.
 * @throws std::bad_alloc On storage failure.
 */
std::vector<Span> ReadSpans(const Path& path, std::vector<Segment>& sources) {
    std::vector<Span> spans;
    spans.reserve(path.Commands().size() * 2);
    Point      start{}, current{};
    size_t     first  = 0;
    const auto finish = [&]() {
        Partition(spans, {current, {}, {}, start, false});
        if (first == spans.size()) {
            return;
        }
        double top = start.y_, left = start.x_;
        for (size_t i = first; i < spans.size(); ++i) {
            const auto end = spans[i].curve_.end_;
            top            = std::min(top, end.y_);
            left           = std::min(left, end.x_);
        }
        for (; first < spans.size(); ++first) {
            spans[first].bounds_ = {top, left};
        }
    };
    for (const auto& command : path.Commands()) {
        const auto points = command.CubicPoints(current);
        if (command.IsCurve()) {
            const Segment curve{current, points[0], points[1], points[2], true};
            if (IsStraight(curve)) {
                Partition(spans, {current, {}, {}, curve.end_, false});
                current = curve.end_;
                continue;
            }
            const auto append = [&](Segment part) {
                sources.push_back(part);
                Partition(spans, part, sources.size());
            };
            /*
             * Exact degree reduction avoids inventing an inflection from
             * numerical cancellation in an elevated quadratic.
             */
            if (command.verb_ == PathVerb::QUADRATIC || IsQuadratic(curve)) {
                const auto begin = spans.size();
                append(curve);
                for (size_t i = begin; i < spans.size(); ++i) {
                    spans[i].quadratic_ = true;
                }
                current = curve.end_;
                continue;
            }
            const double cut = BranchCut(curve);
            if (cut > 0 && cut < 1) {
                auto [left, right] = Split(curve, cut);
                left.end_ = right.start_ = OutputPoint(left.end_);
                left.first_              = OutputPoint(left.first_);
                left.second_             = OutputPoint(left.second_);
                right.first_             = OutputPoint(right.first_);
                right.second_            = OutputPoint(right.second_);
                append(left);
                append(right);
            } else {
                append(curve);
            }
            current = points[2];
        } else if (command.verb_ == PathVerb::LINE) {
            Partition(spans, {current, {}, {}, points[0], false});
            current = points[0];
        } else {
            finish();
            if (command.verb_ == PathVerb::MOVE) {
                start = points[0];
            }
            current = start;
        }
    }
    finish();
    return spans;
}

/**
 * @brief Compute the largest coordinate separation.
 * @param a First position.
 * @param b Second position.
 * @return Distance in path units.
 */
double Distance(Point a, Point b) noexcept {
    return std::max(std::abs(a.x_ - b.x_), std::abs(a.y_ - b.y_));
}

/**
 * @brief Reject disjoint monotone intervals before subdividing.
 * @param a First piece.
 * @param b Second piece.
 * @return True when both coordinate projections overlap.
 */
bool Overlap(const Segment& a, const Segment& b) noexcept {
    for (bool horizontal : {false, true}) {
        const auto [a0, a1] = std::minmax({Axis(a.start_, horizontal), Axis(a.end_, horizontal)});
        const auto [b0, b1] = std::minmax({Axis(b.start_, horizontal), Axis(b.end_, horizontal)});
        if (a1 < b0 || b1 < a0) {
            return false;
        }
    }
    return true;
}

/**
 * @brief Reverse a boundary without reversing the order of its geometric locus.
 * @param edge Original piece.
 * @return Reversed control polygon.
 */
Segment Reverse(Segment edge) noexcept {
    std::swap(edge.start_, edge.end_);
    std::swap(edge.first_, edge.second_);
    return edge;
}

/**
 * @brief Recognize coincident directed pieces before searching for isolated roots.
 * @param a First piece.
 * @param b Second piece.
 * @param epsilon Coordinate uncertainty.
 * @return True for equal endpoints and matching controls.
 */
bool Matches(const Segment& a, const Segment& b, double epsilon) noexcept {
    return a.cubic_ == b.cubic_ && Distance(a.start_, b.start_) <= epsilon &&
           Distance(a.end_, b.end_) <= epsilon &&
           (!a.cubic_ ||
            (Distance(a.first_, b.first_) <= epsilon && Distance(a.second_, b.second_) <= epsilon));
}

/**
 * @brief Subtract two positions to obtain a tangent or displacement.
 * @param a End position.
 * @param b Start position.
 * @return Displacement from b to a.
 */
Point Delta(Point a, Point b) noexcept {
    return {a.x_ - b.x_, a.y_ - b.y_};
}

/**
 * @brief Compute a signed determinant for directed vectors.
 * @param a First vector.
 * @param b Second vector.
 * @return Signed parallelogram area.
 */
double Cross(Point a, Point b) noexcept {
    return a.x_ * b.y_ - a.y_ * b.x_;
}

/**
 * @brief Evaluate position and derivative together using forward differences.
 * @param segment Source line or cubic.
 * @param t Parameter in the unit interval.
 * @return Point on the segment followed by its derivative.
 */
std::pair<Point, Point> Evaluate(const Segment& segment, double t) noexcept {
    if (!segment.cubic_) {
        return {Lerp(segment.start_, segment.end_, t), Delta(segment.end_, segment.start_)};
    }

    /*
     * Iterative solvers need no intermediate control polygons. The first and second
     * differences also determine the coefficients of the derivative.
     */
    const auto axis = [&](double p, double q, double r, double s) {
        const auto a = q - p, b = r - q - a, c = s - r - a - 2 * b;
        return std::pair{p + t * (3 * a + t * (3 * b + t * c)), 3 * (a + t * (2 * b + t * c))};
    };
    const auto [x, dx] =
        axis(segment.start_.x_, segment.first_.x_, segment.second_.x_, segment.end_.x_);
    const auto [y, dy] =
        axis(segment.start_.y_, segment.first_.y_, segment.second_.y_, segment.end_.y_);
    return {
        { x,  y},
        {dx, dy}
    };
}

/**
 * @brief Refine a unique transverse intersection using both tangent vectors.
 * @param a First monotone subcurve.
 * @param b Second monotone subcurve.
 * @param epsilon Maximum residual in user coordinates.
 * @return Local parameters or no value if subdivision is still required.
 */
std::optional<std::pair<double, double>>
Crossing(const Segment& a, const Segment& b, double epsilon) noexcept {
    /*
     * Every secant lies in its curve's derivative cone. A common strict sign
     * across both cones proves two distinct crossings are impossible.
     */
    const auto chordA = Delta(a.end_, a.start_), chordB = Delta(b.end_, b.start_);
    const auto determinant = Cross(chordA, chordB);
    if (determinant == 0) {
        return std::nullopt;
    }
    const auto offset = Delta(b.start_, a.start_);
    double     u = Cross(offset, chordB) / determinant, v = Cross(offset, chordA) / determinant;
    if (!(u >= 0 && u <= 1 && v >= 0 && v <= 1)) {
        return std::nullopt;
    }

    /*
     * A line contributes its chord at every derivative control point.
     */
    const auto directions = [](const Segment& edge, Point chord) {
        if (!edge.cubic_) {
            return std::array{chord, chord, chord};
        }
        const auto first  = Delta(edge.first_, edge.start_);
        const auto middle = Delta(edge.second_, edge.first_);
        const auto last   = Delta(edge.end_, edge.second_);
        return std::array{first, middle, last};
    };
    for (const auto x : directions(a, chordA)) {
        for (const auto y : directions(b, chordB)) {
            const auto det = Cross(x, y);
            if (determinant > 0 ? det <= 0 : det >= 0) {
                return std::nullopt;
            }
        }
    }

    /*
     * Never clamp a step to a boundary. An escaped iterate needs subdivision.
     */
    for (int i = 0; i < 8; ++i) {
        const auto [p, x] = Evaluate(a, u);
        const auto [q, y] = Evaluate(b, v);
        if (Distance(p, q) <= epsilon) {
            return std::pair{u, v};
        }
        const auto   d   = Delta(q, p);
        const double det = Cross(x, y);
        u += Cross(d, y) / det;
        v += Cross(d, x) / det;
        if (!(u >= 0 && u <= 1 && v >= 0 && v <= 1)) {
            break;
        }
    }
    return std::nullopt;
}

/**
 * @brief Check the control hulls along the normal to a chord.
 * @param a Curve supplying the axis.
 * @param b Other curve in the same coordinate space.
 * @return True if the projected intervals are strictly disjoint.
 */
bool Separated(const Segment& a, const Segment& b) noexcept {
    const auto chord   = Delta(a.end_, a.start_);
    const auto project = [&](Point p) {
        return Equal(p, a.end_) ? 0. : Cross(chord, Delta(p, a.start_));
    };
    const double p = project(b.start_), q = project(b.end_);
    if ((p <= 0 && q >= 0) || (q <= 0 && p >= 0)) {
        return false;
    }
    if (p > 0) {
        return std::min({p, q, project(b.first_), project(b.second_)}) >
               std::max({0., project(a.first_), project(a.second_)});
    }
    return std::max({p, q, project(b.first_), project(b.second_)}) <
           std::min({0., project(a.first_), project(a.second_)});
}

/**
 * @brief Bound deviation from a chord without normalizing the perpendicular.
 * @param s Non-degenerate cubic.
 * @param tolerance Maximum deviation in path coordinates.
 * @return Whether the control hull lies within the chord strip.
 */
bool Flat(const Segment& s, double tolerance) noexcept {
    const auto chord = Delta(s.end_, s.start_);
    const auto limit = tolerance * Distance(s.start_, s.end_);
    return std::abs(Cross(chord, Delta(s.first_, s.start_))) <= limit &&
           std::abs(Cross(chord, Delta(s.second_, s.start_))) <= limit;
}

/**
 * @brief Locate all contacts by repeatedly reducing the larger monotone interval.
 * @param a First subcurve.
 * @param b Second subcurve.
 * @param ta Start parameter on first span.
 * @param tb Start parameter on second span.
 * @param da Width of first parameter interval.
 * @param db Width of second parameter interval.
 * @param left Cuts on the first span.
 * @param right Cuts on the second span.
 * @param epsilon Coordinate error bound.
 * @param budget Remaining subdivision work for this operation.
 * @return False for unresolved coincidence or exhausted precision.
 * @throws std::bad_alloc On intersection storage failure.
 */
bool Intersect(
    const Segment&       a,
    const Segment&       b,
    double               ta,
    double               tb,
    double               da,
    double               db,
    std::vector<double>& left,
    std::vector<double>& right,
    double               epsilon,
    int&                 budget) {
    if (!Overlap(a, b)) {
        return true;
    }
    if (--budget < 0 || da < 1e-18 || db < 1e-18) {
        return false;
    }

    /*
     * Use exact line parameters where possible, including partial collinear overlap.
     */
    if (!a.cubic_ && !b.cubic_) {
        const double ax = a.end_.x_ - a.start_.x_, ay = a.end_.y_ - a.start_.y_;
        const double bx = b.end_.x_ - b.start_.x_, by = b.end_.y_ - b.start_.y_;
        const double dx = b.start_.x_ - a.start_.x_, dy = b.start_.y_ - a.start_.y_;
        const double det = ax * by - ay * bx;
        if (det != 0) {
            const double u = (dx * by - dy * bx) / det, v = (dx * ay - dy * ax) / det;
            if (u >= 0 && u <= 1 && v >= 0 && v <= 1) {
                left.push_back(u);
                right.push_back(v);
            }
        } else if (dx * ay == dy * ax) {
            for (auto p : {a.start_, a.end_}) {
                right.push_back(std::clamp(
                    std::abs(bx) > std::abs(by) ? (p.x_ - b.start_.x_) / bx
                                                : (p.y_ - b.start_.y_) / by,
                    0.,
                    1.));
            }
            for (auto p : {b.start_, b.end_}) {
                left.push_back(std::clamp(
                    std::abs(ax) > std::abs(ay) ? (p.x_ - a.start_.x_) / ax
                                                : (p.y_ - a.start_.y_) / ay,
                    0.,
                    1.));
            }
        }
        return true;
    }

    /*
     * Both parameter windows must converge to the same point before registering a crossing.
     */
    const auto sizeA = Distance(a.start_, a.end_), sizeB = Distance(b.start_, b.end_);
    if (std::max(sizeA, sizeB) <= epsilon) {
        left.push_back(ta + da * 0.5);
        right.push_back(tb + db * 0.5);
        return true;
    }
    /*
     * When two tangents nearly agree, axis-aligned bounds overlap long
     * after the curves diverge. Chord normals separate those branches.
     */
    if (Separated(a, b) || Separated(b, a)) {
        return true;
    }
    if (const auto crossing = Crossing(a, b, epsilon)) {
        left.push_back(ta + da * crossing->first);
        right.push_back(tb + db * crossing->second);
        return true;
    }
    /*
     * At tangencies the two derivative cones overlap. Once the entirety
     * of both curves lies inside the error strip around their chords,
     * subdividing further can produce thousands of indistinguishable roots.
     */
    if (Flat(a, epsilon) && Flat(b, epsilon)) {
        for (double u : {0., 1.}) {
            for (double v : {0., 1.}) {
                if (Distance(u == 0 ? a.start_ : a.end_, v == 0 ? b.start_ : b.end_) <= epsilon) {
                    left.push_back(ta + da * u);
                    right.push_back(tb + db * v);
                    return true;
                }
            }
        }
        const auto x = Delta(a.end_, a.start_), y = Delta(b.end_, b.start_);
        const auto d   = Delta(b.start_, a.start_);
        const auto det = Cross(x, y);
        if (det != 0) {
            const double u = Cross(d, y) / det, v = Cross(d, x) / det;
            if (u >= 0 && u <= 1 && v >= 0 && v <= 1) {
                left.push_back(ta + da * u);
                right.push_back(tb + db * v);
                return true;
            }
        }
    }
    if (sizeA >= sizeB) {
        const auto [lo, hi] = Split(a, 0.5);
        return Intersect(lo, b, ta, tb, da * 0.5, db, left, right, epsilon, budget) &&
               Intersect(hi, b, ta + da * 0.5, tb, da * 0.5, db, left, right, epsilon, budget);
    }
    const auto [lo, hi] = Split(b, 0.5);
    return Intersect(a, lo, ta, tb, da, db * 0.5, left, right, epsilon, budget) &&
           Intersect(a, hi, ta, tb + db * 0.5, da, db * 0.5, left, right, epsilon, budget);
}

/**
 * @brief Classify a point using a half-open ray against the original polynomial spans.
 * @param spans Axis-monotone pieces of one operand.
 * @param point Off-boundary sample.
 * @param rule Interior convention.
 * @param owner Span whose tangent generated the sample.
 * @param positive Whether the sample is to the left of the tangent.
 * @return Whether the sample is inside.
 */
bool Inside(
    std::span<const Span> spans,
    Point                 point,
    FillRule              rule,
    const Span*           owner,
    bool                  positive) noexcept {
    int winding = 0;
    for (const auto& span : spans) {
        const auto& edge = span.curve_;
        const auto  a = edge.start_, b = edge.end_;
        if ((a.y_ > point.y_) == (b.y_ > point.y_) || std::max(a.x_, b.x_) <= point.x_) {
            continue;
        }

        /*
         * One monotone interval has exactly one ray crossing. Only ambiguous x bounds need
         * refinement.
         */
        if (&span == owner) {
            /*
             * Monotonicity fixes the ray crossing of the sampled edge itself.
             * Only unrelated edges require solving a polynomial.
             */
            if (positive == (b.y_ > a.y_)) {
                winding += positive ? 1 : -1;
            }
            continue;
        }
        if (std::min(a.x_, b.x_) <= point.x_) {
            double lo = 0, hi = 1;
            double t = (point.y_ - a.y_) / (b.y_ - a.y_);
            double x = std::lerp(a.x_, b.x_, t);
            if (edge.cubic_) {
                /*
                 * Solve y(t) on its monotone interval. Bisection protects flat
                 * tangents and keeps the iteration inside the original span.
                 */
                for (int i = 0; i < 56; ++i) {
                    const auto [p, d] = Evaluate(edge, t);
                    x                 = p.x_;
                    if (p.y_ == point.y_) {
                        break;
                    }
                    const bool below = (p.y_ > point.y_) == (a.y_ > point.y_);
                    if (below) {
                        lo = t;
                    } else {
                        hi = t;
                    }
                    if ((p.x_ > point.x_) == (below ? b.x_ > point.x_ : a.x_ > point.x_)) {
                        break;
                    }
                    const double next = d.y_ == 0 ? t : t + (point.y_ - p.y_) / d.y_;
                    if (next == t && d.y_ != 0) {
                        break;
                    }
                    t = next > lo && next < hi && i < 10 ? next : std::midpoint(lo, hi);
                }
            }
            if (x <= point.x_) {
                continue;
            }
        }
        winding += b.y_ > a.y_ ? 1 : -1;
    }
    return rule == FillRule::WINDING ? winding != 0 : winding % 2 != 0;
}

/**
 * @brief Source span and its oriented parameter interval.
 */
using Range = std::tuple<const Span*, double, double>;

/**
 * @brief Keep the endpoint tangent unchanged when snapping a cut to the output grid.
 * @param point Exact position on the source curve.
 * @param control Adjacent control point.
 * @return Translated and quantized handle.
 */
Point OutputHandle(Point point, Point control) noexcept {
    const auto anchor = OutputPoint(point);
    return OutputPoint({anchor.x_ + (control.x_ - point.x_), anchor.y_ + (control.y_ - point.y_)});
}

/**
 * @brief Recover a single control using both tangents at the rounded endpoints.
 * @param edge Degree-elevated segment after clipping.
 * @param start Shared output start.
 * @param end Shared output end.
 * @param precise Keep the handle on the double precision grid.
 * @return A finite quadratic control, or no value when degree reduction would be unstable.
 */
std::optional<Point>
QuadraticHandle(const Segment& edge, Point start, Point end, bool precise) noexcept {
    const Point  a = Delta(edge.first_, edge.start_), b = Delta(edge.second_, edge.end_);
    const double det = Cross(a, b);
    const Point  fallback{
        std::midpoint(start.x_ + 1.5 * a.x_, end.x_ + 1.5 * b.x_),
        std::midpoint(start.y_ + 1.5 * a.y_, end.y_ + 1.5 * b.y_)};
    Point result = fallback;
    if (det != 0) {
        const auto   chord = Delta(end, start);
        const double t = Cross(chord, b) / det, u = Cross(chord, a) / det;
        const Point  hit{start.x_ + a.x_ * t, start.y_ + a.y_ * t};
        const double scale = std::max(
            {1., std::abs(start.x_), std::abs(start.y_), std::abs(end.x_), std::abs(end.y_)});
        if (t >= 0 && u >= 0 && Distance(hit, fallback) <= scale * 1e-5) {
            result = hit;
        }
    }
    if (std::max(std::abs(result.x_), std::abs(result.y_)) > 1048576.) {
        return std::nullopt;
    }
    return precise ? result : OutputPoint(result);
}

/**
 * @brief Find the outbound tangent, including cusps with a zero initial derivative.
 * @param edge Segment pointing away from a vertex.
 * @return First nonzero vector in the control polygon relative to its origin.
 */
Point Direction(const Segment& edge) noexcept {
    Point end = edge.end_;
    if (edge.cubic_) {
        if (!Equal(edge.start_, edge.first_)) {
            end = edge.first_;
        } else if (!Equal(edge.start_, edge.second_)) {
            end = edge.second_;
        }
    }
    return {end.x_ - edge.start_.x_, end.y_ - edge.start_.y_};
}

/**
 * @brief Rank tangents at a junction counterclockwise from the incoming half-edge.
 * @param back Tangent pointing back to the previous vertex.
 * @param out Candidate outgoing tangent.
 * @return Positive turn in radians, with a retrace ranked last.
 */
double JunctionAngle(Point back, Point out) noexcept {
    const double radians =
        std::atan2(back.y_ * out.x_ - back.x_ * out.y_, back.x_ * out.x_ + back.y_ * out.y_);
    return radians > 0 ? radians : radians + 2 * std::numbers::pi;
}

/**
 * @brief Select an initial boundary after a discarded leading interval.
 * @param skipped Non-boundary intervals in source order.
 * @param active Oriented boundary segments.
 * @param ranges Source ranges.
 * @param first Default first segment in sorted traversal order.
 * @param epsilon Shared vertex tolerance.
 * @return Starting edge and whether it is reversed relative to its active orientation.
 */
std::pair<size_t, bool> StartEdge(
    std::span<const std::pair<Point, Point>> skipped,
    std::span<const Segment>                 active,
    std::span<const Range>                   ranges,
    size_t                                   first,
    double                                   epsilon) {
    const auto forward  = [&](size_t i) { return std::get<1>(ranges[i]) < std::get<2>(ranges[i]); };
    const auto fallback = std::pair{first, forward(first)};
    if (skipped.empty()) {
        return fallback;
    }
    Point vertex = skipped.front().first;
    for (size_t step = 0; step < skipped.size(); ++step) {
        for (const bool original : {true, false}) {
            for (size_t i = 0; i < active.size(); ++i) {
                const bool  reverse = original != forward(i);
                const Point start   = reverse ? active[i].end_ : active[i].start_;
                if (Distance(start, vertex) <= epsilon) {
                    return {i, reverse};
                }
            }
        }
        const auto previous = std::find_if(skipped.begin(), skipped.end(), [&](const auto& edge) {
            return Distance(edge.second, vertex) <= epsilon;
        });
        if (previous == skipped.end() ||
            Distance(previous->first, skipped.front().first) <= epsilon) {
            break;
        }
        vertex = previous->first;
    }
    return fallback;
}

/**
 * @brief Trace contours in bounding-box and source order with stable junction choices.
 * @param active Fragments oriented with the interior on the left.
 * @param ranges Corresponding source intervals.
 * @param skipped Discarded intervals preceding the first boundary.
 * @param epsilon Endpoint matching tolerance.
 * @param scale Maximum absolute coordinate for estimating rounding error.
 * @return Closed contours, or no result for an unmatched junction.
 * @throws std::bad_alloc On storage failure.
 */
std::optional<Path> Trace(
    std::span<Segment>                       active,
    std::span<const Range>                   ranges,
    std::span<const std::pair<Point, Point>> skipped,
    double                                   epsilon,
    double                                   scale) {
    Path result;
    if (active.empty()) {
        return result;
    }
    /*
     * A short edge can collapse or reverse relative to its neighbour on the
     * float grid. Keep the entire connected arrangement in double precision
     * when a fragment is only a few rounding units long.
     */
    const double resolution = scale * 16 * std::numeric_limits<float>::epsilon();
    const bool   precise    = std::ranges::any_of(active, [&](const Segment& edge) {
        return Distance(edge.start_, edge.end_) <= resolution;
    });
    if (precise) {
        /*
         * Solving on two independent spans can differ by a few double ulps.
         * Share the same coordinate across contours meeting at a junction.
         */
        for (size_t i = 0; i < active.size(); ++i) {
            for (auto* p : {&active[i].start_, &active[i].end_}) {
                for (const auto& edge : active.first(i)) {
                    if (Distance(*p, edge.start_) <= epsilon) {
                        *p = edge.start_;
                        break;
                    }
                    if (Distance(*p, edge.end_) <= epsilon) {
                        *p = edge.end_;
                        break;
                    }
                }
            }
        }
    }
    const auto vertex = [precise](Point p) { return precise ? p : OutputPoint(p); };
    result.ReserveCommands(active.size() + 2);
    std::vector<size_t> order(active.size());
    std::iota(order.begin(), order.end(), 0);
    const auto before = [&](size_t a, size_t b) {
        return std::get<0>(ranges[a])->bounds_ < std::get<0>(ranges[b])->bounds_;
    };
    if (!std::is_sorted(order.begin(), order.end(), before)) {
        std::stable_sort(order.begin(), order.end(), before);
    }
    std::vector<unsigned char> used(active.size());
    std::vector<size_t>        walk;
    walk.reserve(active.size());
    const auto [initial, direction] = StartEdge(skipped, active, ranges, order.front(), epsilon);
    for (size_t index = 0; index <= order.size(); ++index) {
        const auto first = index == 0 ? initial : order[index - 1];
        if (used[first]) {
            continue;
        }
        /*
         * Follow the chosen initial direction. Maintain the same
         * occupied side when switching operands at a crossing.
         */
        const bool reverse =
            index == 0 ? direction : std::get<1>(ranges[first]) < std::get<2>(ranges[first]);
        const auto edgeAt = [&](size_t i) { return reverse ? Reverse(active[i]) : active[i]; };
        /*
         * A closed walk can visit a junction more than once. When it returns to
         * an earlier vertex, emit only the suffix as a closed contour. Its removal
         * leaves a simple prefix ending at the same vertex, with every retained
         * edge used once. Compare output vertices too, since conversion to float
         * may make distinct high-precision junctions coincide.
         */
        const auto emit = [&](std::span<const size_t> cycle) {
            const Point origin = vertex(edgeAt(cycle.front()).start_);
            Point       anchor = origin, joint = origin;
            result.MoveTo(origin);
            for (const auto i : cycle) {
                const auto edge  = edgeAt(i);
                const bool close = i == cycle.back();
                /*
                 * Defer straight runs until their turn is known. Only collapse
                 * forward collinear pieces, never a backtrack or a cubic.
                 */
                const Point target = close ? origin : vertex(edge.end_);
                if (!Equal(anchor, joint)) {
                    const double x = joint.x_ - anchor.x_, y = joint.y_ - anchor.y_;
                    const double u = target.x_ - joint.x_, v = target.y_ - joint.y_;
                    if (edge.cubic_ || x * v != y * u || x * u + y * v < 0) {
                        result.LineTo(joint);
                        anchor = joint;
                    }
                }
                if (edge.cubic_) {
                    const auto control = std::get<0>(ranges[i])->quadratic_
                                             ? QuadraticHandle(edge, joint, target, precise)
                                             : std::nullopt;
                    if (control) {
                        result.QuadraticTo(*control, target);
                    } else {
                        result.CubicTo(
                            precise ? edge.first_ : OutputHandle(edge.start_, edge.first_),
                            precise ? edge.second_ : OutputHandle(edge.end_, edge.second_),
                            target);
                    }
                    anchor = target;
                }
                joint = target;
                if (close) {
                    if (!Equal(anchor, joint)) {
                        result.LineTo(joint);
                    }
                    result.Close();
                }
            }
        };
        auto next = first;
        for (;;) {
            used[next]        = 1;
            const auto edge   = edgeAt(next);
            const auto end    = edge.end_;
            const auto target = vertex(end);
            walk.push_back(next);
            const auto hit = std::find_if(walk.begin(), walk.end(), [&](size_t i) {
                const auto start = reverse ? active[i].end_ : active[i].start_;
                return Distance(start, end) <= epsilon || Equal(vertex(start), target);
            });
            if (hit != walk.end()) {
                emit(std::span(hit, walk.end()));
                walk.erase(hit, walk.end());
                if (walk.empty()) {
                    break;
                }
            }
            /*
             * Resolve contacts by tangent angle. An arbitrary matching edge
             * can splice the outer contour into a hole at a self-crossing.
             * Ordinary degree-two vertices require no trigonometry.
             */
            next = active.size();
            for (auto i : order) {
                const auto start = reverse ? active[i].end_ : active[i].start_;
                if (used[i] || Distance(start, end) > epsilon) {
                    continue;
                }
                if (next != active.size()) {
                    const auto back = Direction(Reverse(edgeAt(walk.back())));
                    if (JunctionAngle(back, Direction(edgeAt(i))) >=
                        JunctionAngle(back, Direction(edgeAt(next)))) {
                        continue;
                    }
                }
                next = i;
            }
            if (next == active.size()) {
                return std::nullopt;
            }
        }
    }
    return result;
}

}

/**
 * @brief Build a winding boundary from intersection parameters on original lines and cubics.
 * @param first First source.
 * @param second Second source.
 * @param operation Binary set predicate.
 * @param firstRule First winding rule.
 * @param secondRule Second winding rule.
 * @return A curve-preserving path, or no result for an ambiguous topology.
 * @throws std::bad_alloc On working storage failure.
 */
std::optional<Path> CombineCurves(
    const Path&   first,
    const Path&   second,
    PathOperation operation,
    FillRule      firstRule,
    FillRule      secondRule) {
    if (first.Commands().size() + second.Commands().size() > 4096) {
        return std::nullopt;
    }
    std::vector<Segment> sources;
    auto                 a = ReadSpans(first, sources), b = ReadSpans(second, sources);
    const std::size_t    count = a.size() + b.size();
    if (count > 1024) {
        return std::nullopt;
    }

    /*
     * Scale numerical thresholds with coordinate magnitude, independently of render tolerance.
     */
    double             scale = 1;
    std::vector<Span*> spans;
    spans.reserve(count);
    for (auto* operand : {&a, &b}) {
        for (auto& span : *operand) {
            const auto p = span.curve_.start_, q = span.curve_.end_;
            scale =
                std::max({scale, std::abs(p.x_), std::abs(p.y_), std::abs(q.x_), std::abs(q.y_)});
            spans.push_back(&span);
        }
    }
    const double epsilon = scale * (9 * std::numeric_limits<double>::epsilon());
    int          budget  = 200000;
    for (std::size_t i = 0; i < count; ++i) {
        auto& left = *spans[i];
        for (std::size_t j = i + 1; j < count; ++j) {
            auto&       right = *spans[j];
            const auto& u     = left.curve_;
            const auto& v     = right.curve_;
            if (!Overlap(u, v) || Matches(u, v, epsilon) || Matches(u, Reverse(v), epsilon)) {
                continue;
            }

            /*
             * Adjacent monotone spans touching only at an endpoint are already split.
             */
            if (Equal(u.start_, v.end_) || Equal(u.end_, v.start_) || Equal(u.start_, v.start_) ||
                Equal(u.end_, v.end_)) {
                const auto touches = [](double a0, double a1, double b0, double b1) {
                    return a0 != a1 && b0 != b1 &&
                           (std::max(a0, a1) <= std::min(b0, b1) ||
                            std::max(b0, b1) <= std::min(a0, a1));
                };
                if (touches(u.start_.x_, u.end_.x_, v.start_.x_, v.end_.x_) ||
                    touches(u.start_.y_, u.end_.y_, v.start_.y_, v.end_.y_)) {
                    continue;
                }
            }
            if (u.cubic_ != v.cubic_) {
                if (u.cubic_) {
                    CutLine(u, v, left.cuts_, right.cuts_);
                } else {
                    CutLine(v, u, right.cuts_, left.cuts_);
                }
                continue;
            }
            if (u.cubic_ && left.source_ != right.source_ &&
                CutAligned(
                    sources[left.source_ - 1],
                    sources[right.source_ - 1],
                    {left.begin_, left.end_},
                    {right.begin_, right.end_},
                    left.cuts_,
                    right.cuts_)) {
                continue;
            }
            if (u.cubic_ && CutSharedArc(u, v, left.cuts_, right.cuts_, epsilon)) {
                continue;
            }
            if (left.quadratic_ && right.quadratic_ &&
                CutQuadratics(u, v, left.cuts_, right.cuts_, epsilon)) {
                continue;
            }
            if (!Intersect(u, v, 0, 0, 1, 1, left.cuts_, right.cuts_, epsilon, budget)) {
                return std::nullopt;
            }
        }
    }

    /*
     * Bound the quadratic graph traversal before expanding a dense crossing set.
     */
    if (count == 0) {
        return Path{};
    }
    std::size_t fragments = count;
    for (const auto* span : spans) {
        fragments += span->cuts_.size();
    }
    if (fragments > 8192) {
        return std::nullopt;
    }

    /*
     * Keep only fragments separating an included face from an excluded one.
     */
    std::vector<Segment> active;
    active.reserve(count);
    /*
     * Store source parameter intervals separately so coincident edges are still
     * compared on their individual monotone pieces before any joining.
     */
    std::vector<Range>                   ranges;
    std::vector<std::pair<Point, Point>> skipped;
    const auto earlier   = [](const auto* a, const auto* b) { return a->bounds_ < b->bounds_; };
    const auto leading   = *std::min_element(spans.begin(), spans.end(), earlier);
    bool       skipFirst = false, started = false;
    ranges.reserve(count);
    for (auto* span : spans) {
        auto& cuts = span->cuts_;
        std::sort(cuts.begin(), cuts.end());
        for (std::size_t i = 0; i <= cuts.size(); ++i) {
            const auto from = i == 0 ? 0.0 : cuts[i - 1];
            const auto to   = i == cuts.size() ? 1.0 : cuts[i];
            if (to <= from) {
                continue;
            }
            auto         piece  = Trim(span->curve_, from, to);
            const double length = Distance(piece.start_, piece.end_);
            if (length <= epsilon * 32) {
                continue;
            }
            const auto   halves = Split(piece, 0.5);
            const auto   middle = halves.first.end_;
            const auto   p      = piece.cubic_ ? halves.first.second_ : piece.start_;
            const auto   q      = piece.cubic_ ? halves.second.first_ : piece.end_;
            const double dx = q.x_ - p.x_, dy = q.y_ - p.y_;
            const double norm = std::hypot(dx, dy);
            if (norm == 0) {
                return std::nullopt;
            }

            /*
             * Classify both sides of the tangent and orient every retained edge uniformly.
             */
            const double offset   = std::min(epsilon * 16, length * 0.01) / norm;
            const auto   included = [&](double sign) {
                const Point sample{middle.x_ - sign * dy * offset, middle.y_ + sign * dx * offset};
                return IncludesPathRegion(
                    Inside(a, sample, firstRule, span, sign > 0),
                    Inside(b, sample, secondRule, span, sign > 0),
                    operation);
            };
            const bool positive  = included(1);
            const bool discarded = positive == included(-1);
            if (!started && span == leading) {
                started   = true;
                skipFirst = discarded;
            }
            if (discarded) {
                if (skipFirst && span->bounds_ == leading->bounds_ && skipped.size() < 128) {
                    skipped.emplace_back(piece.start_, piece.end_);
                }
                continue;
            }
            if (!positive) {
                piece = Reverse(piece);
            }
            if (std::none_of(active.begin(), active.end(), [&](const Segment& edge) {
                    return Matches(piece, edge, epsilon * 64);
                })) {
                active.push_back(piece);
                const double begin = std::lerp(span->begin_, span->end_, from);
                const double end   = std::lerp(span->begin_, span->end_, to);
                ranges.emplace_back(span, positive ? begin : end, positive ? end : begin);
            }
        }
    }
    /*
     * Derivative roots are search boundaries only. Reconstruct neighbouring
     * retained pieces from the source polynomial in a single trim, even
     * when face selection reversed their direction.
     */
    size_t written = 0;
    for (size_t i = 0; i < active.size();) {
        auto [span, start, stop] = ranges[i];
        size_t next              = i + 1;
        if (span->source_) {
            const bool reversed = start > stop;
            while (next < active.size()) {
                const auto [candidate, from, to] = ranges[next];
                /*
                 * Distinct fragments of the same monotone span meet at an
                 * actual intersection. Keep that junction in the output graph
                 * even when both sides happen to be oriented alike.
                 */
                if (candidate == std::get<0>(ranges[next - 1]) ||
                    (!candidate->cuts_.empty() && candidate->cuts_.front() == 0) ||
                    candidate->source_ != span->source_ || reversed != (from > to) ||
                    (reversed ? to != start : from != stop)) {
                    break;
                }
                if (reversed) {
                    start = from;
                } else {
                    stop = to;
                }
                ++next;
            }
            if (next != i + 1) {
                const auto& original = sources[span->source_ - 1];
                auto        merged   = Trim(original, std::min(start, stop), std::max(start, stop));
                active[i]            = reversed ? Reverse(merged) : merged;
            }
        }
        ranges[written]   = {span, start, stop};
        active[written++] = active[i];
        i                 = next;
    }
    active.resize(written);
    return Trace(active, ranges, skipped, epsilon * 64, scale);
}

}
