/**
 * @file surface-line.cc
 * @brief Solves signed line intersections in ordered Bezier leaves.
 * @details C++20 adaptation of NVIDIA USD BRep v1.0.1 SMLib. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "surface-line.h"

#include "line-candidates.h"
#include "line-solve.h"
#include "point-solve.h"
#include "surface-cell.h"
#include "vector-angle.h"

#include "solid/curve/local-extremum.h"
#include "solid/datum/points.h"
#include "solid/nurbs/homogeneous.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>

namespace XOS::TS::Solid {

namespace {
using UV               = glm::dvec2;
using Point            = glm::dvec3;
using Range            = Detail::LineRange;
using Cell             = Detail::SurfaceCell;
constexpr double kZero = 1.e-12;

/**
 * @brief Measures the maximum absolute coordinate for scaled zero tests.
 * @param p Cartesian position.
 * @return Coordinate magnitude.
 */
double Magnitude(Point p) noexcept {
    return std::max({std::abs(p.x), std::abs(p.y), std::abs(p.z)});
}

/**
 * @brief Tests equality of parameters in the local numerical scale.
 * @param a First parameter.
 * @param b Second parameter.
 * @return True within scaled zero.
 */
bool Same(double a, double b) noexcept {
    return std::abs(a - b) <= kZero * (1. + std::max(std::abs(a), std::abs(b)));
}

/**
 * @brief Projects onto a line or quadratic section with the shared bounded solver.
 * @param range Active curve interval.
 * @param target Test position.
 * @param evaluate Curve point, tangent and second derivative in that order.
 * @param fraction Initial relative position within the interval.
 * @return Parameter of the bounded minimum or no value for a singular tangent.
 */
template <class Evaluator>
std::optional<double>
CurveMinimum(UV range, Point target, Evaluator evaluate, double fraction = .5) noexcept {
    const auto sample   = [&](double t, bool) { return std::optional(evaluate(t)); };
    const auto singular = [] { return false; };
    return Detail::CurveExtremum(range, target, CurveExtremumMode::Minimum, sample, singular)
        .Solve(range.x + fraction * (range.y - range.x));
}

/**
 * @brief Two unit-weight poles and the edited knot interval of the coincidence trace.
 */
struct Trace {
    /**
     * @brief Signed parameter limits and reconstructed first and last control points.
     */
    UV    bounds_;
    Point first_, last_;

    /**
     * @brief Builds the segment as in CreateLineSegment followed by EditParameterization.
     * @param origin Line base point.
     * @param direction Unit line direction.
     * @param interval Optional explicit range or the default unit span.
     */
    Trace(Point origin, Point direction, std::optional<UV> interval) noexcept
        : bounds_(interval.value_or(UV(0., 1.))),
          first_(interval ? origin + bounds_.x * direction : origin),
          last_(
              interval ? first_ + ((origin + bounds_.y * direction) - first_)
                       : origin + direction) {
    }

    /**
     * @brief Projects the boundary pole with the analytic line cached for a linear spline.
     * @details Preserve both normalizations and the STEP to NURBS interval conversion.
     * @param point Boundary endpoint in model coordinates.
     * @return Clamped spline parameter, absent for a degenerate segment.
     */
    std::optional<double> DropPoint(Point point) const noexcept {
        const double span   = bounds_.y - bounds_.x;
        const Point  chord  = last_ - first_;
        const double length = glm::length(chord);
        if (!(length > kZero && std::isfinite(length))) {
            return {};
        }
        const Point  origin    = first_ - bounds_.x * (chord / span);
        const Point  direction = chord / length;
        const Point  unit      = direction / glm::length(direction);
        const double parameter = glm::dot(point - origin, unit) / glm::dot(unit, unit);
        const double step      = parameter / (length / span);
        const double native    = bounds_.x + (step - bounds_.x) / span * span;
        if (!std::isfinite(native)) {
            return {};
        }
        return std::clamp(native, bounds_.x, bounds_.y);
    }

    /**
     * @brief Evaluates the degree-one row in the original knot parameterization.
     * @param t Signed line parameter.
     * @return Point on the reparameterized spline segment.
     */
    Point Position(double t) const noexcept {
        const double a = bounds_.y - t, b = t - bounds_.x;
        return (a / (a + b)) * first_ + (b / (a + b)) * last_;
    }

    /**
     * @brief Evaluates the first derivative row without constructing a spline.
     * @param t Signed line parameter.
     * @return Tangent in units of the edited interval.
     */
    Point Tangent(double t) const noexcept {
        const double inverse = 1. / ((bounds_.y - t) + (t - bounds_.x));
        return -inverse * first_ + inverse * last_;
    }
};

/**
 * @brief Retains tensor evaluation scratch across local solves and interval reduction.
 */
class LineSolver {
public:

    /**
     * @brief Normalizes the global line parameter for subdivision.
     * @param surface Immutable tensor surface.
     * @param query Validated line, rectangle and ray controls.
     * @param direction Original segment derivative or unit line direction.
     * @param chart Optional analytic roll frame used during the local Newton solve.
     */
    LineSolver(
        const Surface&           surface,
        const SurfaceLineQuery&  query,
        Point                    direction,
        const Detail::RollChart* chart = nullptr) noexcept
        : surface_(surface),
          chart_(chart),
          patch_(*surface.ControlNet()),
          origin_(query.through_),
          direction_(direction),
          scale_(std::max(glm::length(direction), .1)),
          vector_(direction / scale_),
          length_(glm::length(vector_)),
          unit_(vector_ / length_),
          tolerance_(query.tolerance_),
          interval_(query.interval_),
          ray_(query.ray_) {
        const auto& [u, v] = surface.ControlNet()->basis_;
        low_               = {u.Range().x, v.Range().x};
        high_              = {u.Range().y, v.Range().y};
        naturalLow_        = low_;
        naturalHigh_       = high_;
        if (query.bounds_) {
            const auto& [x, y] = *query.bounds_;
            low_               = {x.x, y.x};
            high_              = {x.y, y.y};
        }
        bilinear_ = u.Count() == 2 && v.Count() == 2;
    }

    /**
     * @brief Visits leaves in cache order, then removes repeated solutions and joins ranges.
     * @param result Isolated solutions and continuous intervals in signed distance order.
     * @return False when the tensor cannot be subdivided.
     */
    bool Solve(LineIntersections& result) {
        if (glm::any(glm::lessThan(low_, naturalLow_)) ||
            glm::any(glm::greaterThan(high_, naturalHigh_))) {
            return false;
        }
        const auto cells = Cell::Cached(surface_);
        if (cells.empty()) {
            return false;
        }
        auto& hits = result.intervals_;
        /*
         * Retain the original cell boxes. SmLSIGlobalSolver clips the parameter
         * rectangle and the expanded line interval separately before the first drop.
         */
        const auto scaled = interval_.value_or(UV(0., 1.)) * scale_;
        for (const auto& cell : cells) {
            UV a = cell.start_, b = cell.end_;
            if (a.x > high_.x || a.y > high_.y || b.x < low_.x || b.y < low_.y) {
                continue;
            }
            if (a.x < low_.x - kZero || a.y < low_.y - kZero || b.x > high_.x + kZero ||
                b.y > high_.y + kZero) {
                a = glm::max(a, low_);
                b = glm::min(b, high_);
                if (Same(a.x, b.x) || Same(a.y, b.y)) {
                    continue;
                }
            }
            auto range = cell.Clip(origin_, vector_, tolerance_, tolerance_);
            if (!range) {
                continue;
            }
            if (interval_) {
                range->x = std::max(range->x, scaled.x);
                range->y = std::min(range->y, scaled.y);
                if (range->x > range->y) {
                    continue;
                }
            }
            if (!ray_ || range->y > 0.) {
                Visit(cell, a, b, *range, hits);
            }
        }
        if (hits.empty()) {
            return true;
        }
        if (ray_) {
            hits.resize(1);
        }
        for (auto& pair : hits) {
            for (auto* h : {&pair.first, &pair.second}) {
                h->parameter_ /= scale_;
                h->point_ = origin_ + h->parameter_ * direction_;
            }
        }
        Reduce(hits);
        if (!StraightEdge(result)) {
            Combine(result);
        }
        return true;
    }

private:

    /**
     * @brief Checks a patch limit for an open end or a full degree knot.
     * @param axis Tensor direction.
     * @param value Boundary parameter.
     * @return True for C0 or lower continuity.
     */
    bool Boundary(int axis, double value) const noexcept {
        if (value == low_[axis] || value == high_[axis]) {
            return true;
        }
        const auto& basis = surface_.ControlNet()->basis_[axis];
        const auto  knots = basis.Knots();
        const auto  range = std::equal_range(knots.begin(), knots.end(), value);
        return std::size_t(range.second - range.first) >= basis.Degree();
    }

    /**
     * @brief Applies the line and surface normality and endpoint tests of sm_FilterSolution.
     * @param hit Local intersection candidate.
     * @param range Clipped parameter range.
     * @param low First corner of the active rectangle.
     * @param high Second corner of the active rectangle.
     * @return True for an accepted solution.
     */
    bool Keep(const LineHit& hit, UV range, UV low, UV high) noexcept {
        if (hit.deviation_ < kZero) {
            return true;
        }
        const auto p = origin_ + hit.parameter_ * unit_ * length_;
        Point      sample;
        if (!patch_.Position(low + UV(.456, .6789) * (high - low), sample)) {
            return false;
        }
        if (hit.deviation_ < 10. * kZero * (1. + std::max(Magnitude(p), Magnitude(sample)))) {
            return true;
        }
        const auto j = patch_.Evaluate(hit.uv_.x, hit.uv_.y, false);
        if (!j) {
            return false;
        }
        const auto       diff    = p - j->point_;
        const auto       n       = glm::cross(j->du_, j->dv_);
        const auto       tangent = unit_ * length_;
        const double     gap     = glm::length(diff);
        constexpr double kAngle  = 5. * (std::numbers::pi / 180.);
        if (gap > kZero && std::abs(glm::dot(n, diff)) > std::cos(kAngle) * glm::length(n) * gap &&
            std::abs(glm::dot(tangent, diff)) < std::sin(kAngle) * glm::length(tangent) * gap) {
            return true;
        }
        const double dot = glm::dot(tangent, diff);
        if ((Same(hit.parameter_, range.x) && dot > 0.) ||
            (Same(hit.parameter_, range.y) && dot < 0.)) {
            return true;
        }
        for (int i = 0; i < 2; ++i) {
            if (surface_.Domain().period_[i] > 0.) {
                continue;
            }
            const double d = glm::dot(diff, i ? j->dv_ : j->du_);
            if ((Same(hit.uv_[i], low[i]) && d < 0. && Boundary(i, low[i])) ||
                (Same(hit.uv_[i], high[i]) && d > 0. && Boundary(i, high[i]))) {
                return true;
            }
        }
        return false;
    }

    /**
     * @brief Solves the line component of the curve endpoint distance test.
     * @param uv Iso-curve endpoint.
     * @param range Clipped line interval.
     * @param segment Optional spline segment during boundary tracing.
     * @param sample Optional fraction for a CurveMaxDistanceBetween sample.
     * @return Closest line parameter within tolerance.
     */
    std::optional<LineHit> Endpoint(
        UV                    uv,
        UV                    range,
        const Trace*          segment = nullptr,
        std::optional<double> sample  = {}) noexcept {
        Point p;
        if (!patch_.Position(uv, p)) {
            return {};
        }
        const auto parameter = CurveMinimum(
            range,
            p,
            [&](double t) {
                return std::array<Point, 3>{
                    segment ? segment->Position(t) : origin_ + t * unit_ * length_,
                    segment ? segment->Tangent(t) : unit_ * length_,
                    Point(0.)};
            },
            sample.value_or(.5));
        if (!parameter) {
            return {};
        }
        const double t        = *parameter;
        const Point  point    = segment ? segment->Position(t) : origin_ + t * length_ * unit_;
        const double distance = glm::distance(point, p);
        if (sample ? distance > tolerance_ : distance >= tolerance_) {
            return {};
        }
        return LineHit{t, uv, point, distance};
    }

    /**
     * @brief Projects one line endpoint onto a constrained isoparametric curve.
     * @param axis Fixed surface parameter.
     * @param uv Initial boundary coordinates with the fixed parameter set.
     * @param span Varying surface interval.
     * @param t Signed line endpoint.
     * @return Accepted boundary point in line and surface coordinates.
     */
    std::optional<LineHit> ProjectEnd(int axis, UV uv, UV span, double t) noexcept {
        const Point target   = origin_ + t * length_ * unit_;
        const auto  evaluate = [&](double x, bool) {
            uv[1 - axis] = x;
            return patch_.IsoJet(axis, uv);
        };
        const auto singular = [] { return false; };
        const auto parameter =
            Detail::CurveExtremum(span, target, CurveExtremumMode::Minimum, evaluate, singular)
                .Solve(span.x + .5 * (span.y - span.x));
        Point point;
        if (!parameter) {
            return {};
        }
        uv[1 - axis] = *parameter;
        if (!patch_.Position(uv, point)) {
            return {};
        }
        const double gap = glm::distance(target, point);
        if (gap >= tolerance_) {
            return {};
        }
        return LineHit{t, uv, target, gap};
    }

    /**
     * @brief Checks both pairs of endpoints in SmCurve::SimpleCoincidenceChecker order.
     * @param low First corner of the clipped patch.
     * @param high Last corner of the clipped patch.
     * @param range Signed line limits.
     * @param axis Fixed parameter.
     * @param fixed Boundary value.
     * @param inside Line endpoints inside the expanded cell.
     * @param hits Sorted local solutions.
     * @return True if the extremal projections bound a coincident interval.
     */
    bool Edge(
        UV                         low,
        UV                         high,
        UV                         range,
        int                        axis,
        double                     fixed,
        const std::array<bool, 2>& inside,
        std::vector<Range>&        hits) {
        if (!Boundary(axis, fixed)) {
            return false;
        }
        UV a = low, b = high;
        a[axis] = b[axis] = fixed;
        const UV span(a[1 - axis], b[1 - axis]);
        auto     first = Endpoint(a, range), last = Endpoint(b, range);
        if (!first || (last && last->parameter_ < first->parameter_)) {
            std::swap(first, last);
        }
        if (inside[0]) {
            if (const auto start = ProjectEnd(axis, a, span, range.x)) {
                if (!last) {
                    last = first;
                }
                first = start;
            }
        }
        if (inside[1]) {
            if (const auto end = ProjectEnd(axis, b, span, range.y)) {
                last = end;
            }
        }
        if (first && last) {
            const double from = first->uv_[1 - axis], to = last->uv_[1 - axis];
            const UV     limits(first->parameter_, last->parameter_);
            if (limits.y - limits.x < kZero || std::abs(from - to) < kZero) {
                if (last->deviation_ <= first->deviation_) {
                    first = last;
                }
                last.reset();
            } else if (!Same(limits.x, limits.y) && !Same(from, to)) {
                const auto& basis = surface_.ControlNet()->basis_[1 - axis];
                const auto  count =
                    basis.Degree() == 1 && basis.Count() == 2 ? 2 : basis.Degree() + 3;
                bool coincident = true;
                for (unsigned i = 0; i < count; ++i) {
                    const double fraction = double(i) / (count - 1);
                    a[1 - axis]           = from < to ? from + fraction * (to - from)
                                                      : to + (1. - fraction) * (from - to);
                    if (!Endpoint(a, limits, nullptr, fraction)) {
                        coincident = false;
                        break;
                    }
                }
                if (coincident) {
                    Detail::AddLineCandidate(hits, {*first, *last});
                    return true;
                }
            }
        }
        for (const auto& h : {first, last}) {
            if (h && Keep(*h, range, low, high)) {
                Detail::AddLineCandidate(hits, {*h, *h});
            }
        }
        return false;
    }

    /**
     * @brief Processes local intersections and constrained projections of interval ends.
     * @param cell Current Bezier patch.
     * @param a First corner of its active UV rectangle.
     * @param b Last corner of its active UV rectangle.
     * @param range Intersection of the two expanded box intervals.
     * @param hits Candidate buffer.
     */
    void Visit(const Cell& cell, UV a, UV b, UV range, std::vector<Range>& hits) {
        const Detail::LineSolve local{
            patch_, origin_, vector_, Point(range.x, a), Point(range.y, b), tolerance_, chart_};
        std::array<Point, 4> seeds;
        const unsigned       count = local.Seeds(seeds);
        for (unsigned i = 0; i < count; ++i) {
            if (auto hit = local.From(seeds[i]);
                hit && (!ray_ || hit->parameter_ >= -kZero * (1. + Magnitude(origin_))) &&
                Keep(*hit, range, a, b)) {
                Detail::AddLineCandidate(hits, {*hit, *hit});
                if (!cell.polar_.HasPerpendicular(unit_)) {
                    return;
                }
            }
        }
        const UV         center = a + .5 * (b - a);
        const std::array inside{
            cell.Contains(origin_ + range.x * length_ * unit_, tolerance_),
            cell.Contains(origin_ + range.y * length_ * unit_, tolerance_)};
        for (int side = 0; side < 2; ++side) {
            const double t = range[side];
            const auto   p = origin_ + t * length_ * unit_;
            if (inside[side]) {
                const auto m =
                    Detail::MinimizePoint(patch_, p, center, naturalLow_, naturalHigh_, bilinear_);
                if (m && m->distance_ < tolerance_) {
                    const LineHit hit{t, m->uv_, p, m->distance_};
                    if (Keep(hit, range, naturalLow_, naturalHigh_)) {
                        Detail::AddLineCandidate(hits, {hit, hit});
                    }
                }
            }
            const UV limit = side ? b : a;
            if (Edge(a, b, range, 0, limit.x, inside, hits) ||
                Edge(a, b, range, 1, limit.y, inside, hits)) {
                return;
            }
        }
    }

    /**
     * @brief Keeps the lower deviation when all three parameters agree.
     * @param hits Sorted candidates.
     */
    void Reduce(std::vector<Range>& hits) const {
        const UV     merge  = glm::max(1.e-4 * (high_ - low_), 1.e-6 * glm::abs(1. + high_));
        const double tMerge = interval_ ? std::max(
                                              1.e-6 * std::abs(1. + interval_->y),
                                              1.e-4 * (interval_->y - interval_->x))
                                        : 1.e-4;
        const auto   close  = [&](const LineHit& a, const LineHit& b) {
            return std::abs(a.parameter_ - b.parameter_) <= tMerge &&
                   glm::all(glm::lessThanEqual(glm::abs(a.uv_ - b.uv_), merge));
        };
        for (std::size_t i = 0; i < hits.size(); ++i) {
            auto&      h      = hits[i];
            const bool single = h.first.parameter_ == h.second.parameter_;
            for (std::size_t j = i + 1; j < hits.size();) {
                const auto& other = hits[j];
                if (single == (other.first.parameter_ == other.second.parameter_) &&
                    close(h.first, other.first) && close(h.second, other.second)) {
                    if (h.first.deviation_ > other.first.deviation_) {
                        h = other;
                    }
                    hits.erase(hits.begin() + j);
                } else {
                    ++j;
                }
            }
        }
    }

    /**
     * @brief Snaps a drop seed to the closest knot independently in each direction.
     * @param uv Initial surface parameters.
     * @return Snapped parameters in the surface domain.
     */
    UV SnapToKnots(UV uv) const noexcept {
        UV snapped = uv;
        for (int axis = 0; axis < 2; ++axis) {
            double best = 1.e-6 / 100.;
            for (const auto knot : surface_.ControlNet()->basis_[axis].Knots()) {
                const double distance = std::abs(knot - uv[axis]);
                if (distance < best) {
                    best          = distance;
                    snapped[axis] = knot;
                }
            }
        }
        return snapped;
    }

    /**
     * @brief Follows the regular single-span branch of SmSurface::DropIsoCurve.
     * @param trace Reparameterized line segment.
     * @param start Initial line and surface parameters.
     * @param end Upper bound of the segment on the surface.
     * @param axis Fixed parameter of the boundary.
     * @return Final hit if the midpoint and end pass both drop tests.
     */
    std::optional<LineHit>
    DropIso(const Trace& trace, const LineHit& start, double end, int axis) noexcept {
        const UV    uv    = start.uv_;
        const auto  jet   = patch_.Evaluate(uv.x, uv.y, false);
        const Point delta = trace.Tangent(start.parameter_);
        if (!jet || glm::dot(delta, delta) < 1.e-24) {
            return {};
        }
        const auto   normal = glm::cross(jet->du_, jet->dv_);
        const double length = glm::length(normal);
        if (length <= kZero) {
            return {};
        }
        const Point unit      = normal / length;
        const Point projected = delta - unit * glm::dot(delta, unit);
        const Point tangent   = axis ? jet->du_ : jet->dv_;
        if (glm::dot(projected, projected) <= 1.e-24 || glm::dot(tangent, tangent) <= 1.e-24) {
            return {};
        }
        constexpr double kDegree = std::numbers::pi / 180.;
        const double     angle   = Detail::VectorAngle(tangent, projected);
        if (angle >= kDegree && angle <= std::numbers::pi - kDegree) {
            return {};
        }
        UV speed(0.);
        speed[1 - axis]    = angle < kDegree ? 1. : -1.;
        const double scale = glm::length(tangent) / glm::length(delta);
        const double span  = end - start.parameter_;
        double       drop  = 0.;
        UV           test;
        for (const double step : {.5 * span, span}) {
            test               = glm::clamp(uv + speed * step / scale, low_, high_);
            const double t     = std::clamp(start.parameter_ + step, start.parameter_, end);
            const Point  curve = trace.Position(t);
            Point        p;
            const auto   sample = patch_.Evaluate(test.x, test.y, false);
            if (!sample || !patch_.Position(test, p)) {
                return {};
            }
            const auto n = sample->Normal();
            if (!n) {
                return {};
            }
            const double offset = glm::dot(curve - p, *n) / glm::dot(*n, *n);
            if (glm::distance(p + offset * *n, curve) > tolerance_) {
                return {};
            }
            drop = std::max(drop, std::abs(offset));
        }
        if (drop > tolerance_ ||
            (glm::distance(uv, test) < 1.e-6 &&
             (glm::dot(jet->du_, jet->du_) <= kZero || glm::dot(jet->dv_, jet->dv_) <= kZero))) {
            return {};
        }
        return LineHit{end, test, origin_ + end * direction_, drop};
    }

    /**
     * @brief Samples the degree-one segment from its midpoint as in SimpleCoincidenceChecker.
     * @param trace Reparameterized segment.
     * @return True for a nonzero span with at least one interior sample.
     */
    bool SampleOverlap(const Trace& trace) noexcept {
        const double span    = trace.bounds_.y - trace.bounds_.x;
        const double middle  = trace.bounds_.x + .5 * span;
        Point        tangent = trace.Tangent(middle);
        const double length  = glm::length(tangent);
        if (length > kZero) {
            tangent /= length;
        }
        const Point center = trace.Position(middle);
        const auto  mid    = Detail::MinimizePoint(
            patch_,
            center,
            Detail::PolygonGuess(*surface_.ControlNet(), center),
            low_,
            high_,
            bilinear_);
        if (!mid) {
            return false;
        }
        const auto onSurface = [&](const Detail::PointMinimum& m) {
            if (m.distance_ > tolerance_) {
                return false;
            }
            const auto jet = patch_.Evaluate(m.uv_.x, m.uv_.y, false);
            if (!jet) {
                return false;
            }
            const auto normal = jet->Normal();
            return normal && std::abs(glm::dot(tangent, *normal)) < .017;
        };
        int               count    = onSurface(*mid) ? 1 : 0;
        bool              interior = false;
        std::array<UV, 2> seed{mid->uv_, mid->uv_};
        constexpr int     kSteps = 1 + 5;
        for (int i = 1; i <= kSteps; ++i) {
            const double offset = (double(i) / kSteps) / 2.;
            for (int side = 0; side < 2; ++side) {
                const double t = side ? .5 + offset : .5 - offset;
                const auto   m = Detail::MinimizePoint(
                    patch_,
                    trace.Position(trace.bounds_.x + t * span),
                    seed[side],
                    low_,
                    high_,
                    bilinear_);
                if (m && onSurface(*m)) {
                    seed[side] = m->uv_;
                    interior |= i < kSteps;
                    if (++count >= 4) {
                        return true;
                    }
                }
            }
        }
        return interior && count > 1;
    }

    /**
     * @brief Compares global and local coincident solutions ending at a quadratic boundary maximum.
     * @param trace Original degree-one trace.
     * @param axis Fixed surface axis.
     * @param end Exit corner.
     * @param first First boundary pole.
     * @param last Last boundary pole.
     * @param stop Segment exit from the global projection.
     * @return Exit of the matching solution with the smaller start deviation.
     */
    double RefineExit(
        const Trace& trace,
        int          axis,
        UV           end,
        Point        first,
        Point        last,
        double       stop) noexcept {
        const auto& tensor = *surface_.ControlNet();
        const auto& basis  = tensor.basis_[1 - axis];
        if (basis.Degree() != 2 || basis.Count() != 3 || !basis.IsClamped() ||
            basis.Range() != UV(0., 1.) || end[1 - axis] != 1. ||
            !tensor.basis_[axis].IsClamped()) {
            return stop;
        }
        const std::size_t width  = tensor.basis_[0].Count();
        const std::size_t stride = axis ? 1 : width;
        const std::size_t start =
            end[axis] == low_[axis] ? 0 : (axis ? tensor.controls_.size() - width : width - 1);
        const auto* row = tensor.controls_.data() + start;
        if (row[0].w != 1. || row[stride].w != 1. || row[2 * stride].w != 1.) {
            return stop;
        }
        const Point  middle(row[stride]);
        const Point  chord  = last - first;
        const double square = glm::dot(chord, chord);
        if (square < 1.e-24) {
            return stop;
        }
        const double projected = glm::dot(trace.first_ - first, chord) / square;
        if (projected <= stop || projected >= 1.) {
            return stop;
        }
        const auto curve = [&](double t) {
            const double s = 1. - t;
            return std::array<Point, 3>{
                (s * s) * first + (s * t + t * s) * middle + (t * t) * last,
                (-2. * s) * first + (2. * (s - t)) * middle + (2. * t) * last,
                2. * first - 4. * middle + 2. * last};
        };
        const double deviation = glm::distance(curve(projected)[0], trace.first_);
        if (deviation == 0. || deviation >= tolerance_) {
            return stop;
        }
        const auto local = CurveMinimum({0., 1.}, trace.first_, curve);
        if (!local || std::abs(*local - projected) > 1.e-4 ||
            glm::distance(curve(*local)[0], trace.first_) >= deviation) {
            return stop;
        }
        /*
         * GlobalCurveIntersect trims the first interval using the second
         * curve's lower residual interval, then intersects it with the leaf.
         */
        const UV residual(std::max(0., trace.bounds_.x), std::min(projected, trace.bounds_.y));
        if (!Same(residual.x, trace.bounds_.x) || residual.x >= residual.y ||
            Same(residual.x, residual.y)) {
            return stop;
        }
        const auto exit = Endpoint(end, residual, &trace);
        return exit && std::abs(exit->parameter_ - stop) <= 1.e-4 ? exit->parameter_ : stop;
    }

    /**
     * @brief Follows FindBoundaryStartPoints over the breaks of a straight boundary.
     * @param trace Reparameterized line segment.
     * @param axis Constant surface parameter.
     * @param entry First contact with the unextended edge.
     * @param exit Last contact with the unextended edge.
     * @return First successful drop extended over consecutive accepted intervals.
     */
    std::optional<Range>
    DropBoundary(const Trace& trace, int axis, double entry, double exit) noexcept {
        const auto& tensor  = *surface_.ControlNet();
        const auto  project = [&](double t) {
            const Point point = trace.Position(t);
            return Detail::MinimizePoint(
                patch_, point, Detail::PolygonGuess(tensor, point), low_, high_, bilinear_);
        };
        const UV              span = trace.bounds_;
        std::array<double, 4> breaks{span.x, entry, exit, span.y};
        constexpr double      kSnap = 1.e-6 / 100.;
        if (entry - span.x < kSnap) {
            breaks[1] = span.x;
        }
        if (span.y - exit < kSnap) {
            breaks[2] = span.y;
        }
        /*
         * An extension beyond the first corner must start within the
         * intersection tolerance to qualify for the start point solve.
         */
        const int begin = entry - span.x > tolerance_ ? 2 : 1;
        for (int i = begin; i <= 2; ++i) {
            const double lo = breaks[i - 1], hi = breaks[i];
            if (hi <= lo) {
                continue;
            }
            const auto mid = project(lo + .5 * (hi - lo));
            if (!mid || mid->distance_ > tolerance_) {
                continue;
            }
            const auto seed = project(lo);
            if (!seed || seed->distance_ > tolerance_) {
                continue;
            }
            const LineHit left{
                lo, SnapToKnots(seed->uv_), origin_ + lo * direction_, seed->distance_};
            auto right = DropIso(trace, left, hi, axis);
            if (!right) {
                continue;
            }
            for (int j = i + 1; j < 4; ++j) {
                if (breaks[j] <= right->parameter_) {
                    continue;
                }
                const auto extended = DropIso(trace, left, breaks[j], axis);
                if (!extended) {
                    break;
                }
                right = extended;
            }
            return Range{left, *right};
        }
        return {};
    }

    /**
     * @brief Checks the reference line segment for a complete straight edge overlap.
     * @param result Candidate endpoints and output ranges.
     * @return True when the line segment establishes a coincident interval.
     */
    bool StraightEdge(LineIntersections& result) {
        auto& hits = result.intervals_;
        if (hits.size() == 1 && hits.front().first.parameter_ == hits.front().second.parameter_) {
            return false;
        }
        for (int axis = 0; axis < 2; ++axis) {
            const double fixed = hits.front().first.uv_[axis];
            if ((!Same(fixed, low_[axis]) && !Same(fixed, high_[axis])) ||
                !std::ranges::all_of(hits, [&](const auto& h) {
                    return Same(h.first.uv_[axis], fixed) && Same(h.second.uv_[axis], fixed);
                })) {
                continue;
            }
            UV a = low_, b = high_;
            a[axis] = b[axis] = Same(fixed, low_[axis]) ? low_[axis] : high_[axis];
            Point p, q;
            if (!patch_.Position(a, p) || !patch_.Position(b, q)) {
                continue;
            }
            double first = glm::dot(p - origin_, direction_),
                   last  = glm::dot(q - origin_, direction_);
            if (glm::distance(origin_ + first * direction_, p) > tolerance_ ||
                glm::distance(origin_ + last * direction_, q) > tolerance_) {
                continue;
            }
            if (first > last) {
                std::swap(first, last);
                std::swap(a, b);
            }
            const Trace trace(origin_, direction_, interval_);
            const UV    span = trace.bounds_;
            double      lo   = std::max(first, span.x);
            double      hi   = std::min(last, span.y);
            if (lo >= hi || !SampleOverlap(trace)) {
                continue;
            }
            if (lo > span.x && lo < hi) {
                const auto entry = Endpoint(a, span, &trace);
                if (!entry) {
                    continue;
                }
                lo = entry->parameter_;
            }
            const int boundary = axis + (a[axis] == high_[axis] ? 2 : 0);
            const int crossing = 1 - axis + (b[1 - axis] == high_[1 - axis] ? 2 : 0);
            if (hi < span.y && crossing < boundary) {
                const auto exit = Endpoint(b, span, &trace);
                if (!exit) {
                    continue;
                }
                hi = exit->parameter_;
            } else if (hi < span.y) {
                const auto stop = trace.DropPoint(b[1 - axis] == high_[1 - axis] ? q : p);
                if (!stop) {
                    continue;
                }
                hi = *stop;
                if (low_ == naturalLow_ && high_ == naturalHigh_ && lo == span.x) {
                    hi = RefineExit(trace, axis, b, p, q, hi);
                }
            }
            if (hi <= lo) {
                continue;
            }
            if (const auto overlap = DropBoundary(trace, axis, lo, hi)) {
                hits.clear();
                hits.push_back(*overlap);
                return true;
            }
        }
        return false;
    }

    /**
     * @brief Projects the intervening line midpoint into the expanded UV rectangle.
     * @param a Previous solution endpoint.
     * @param b Next solution start.
     * @return True when the two hits can be joined.
     */
    bool Coincident(const LineHit& a, const LineHit& b) noexcept {
        const double dt = b.parameter_ - a.parameter_;
        if (dt < -1.e-6 ||
            (std::abs(dt) < 1.e-6 &&
             glm::any(glm::greaterThan(glm::abs(a.uv_ - b.uv_), .99 * (high_ - low_))))) {
            return false;
        }
        UV lo = glm::max(low_, glm::min(a.uv_, b.uv_)),
           hi = glm::min(high_, glm::max(a.uv_, b.uv_));
        if (glm::any(glm::greaterThan(lo, hi))) {
            return false;
        }
        const double expand =
            1.1 * kZero *
            (1. +
             std::max(
                 {std::abs(a.uv_.x), std::abs(a.uv_.y), std::abs(b.uv_.x), std::abs(b.uv_.y)}));
        lo = glm::max(low_, lo - expand);
        hi = glm::min(high_, hi + expand);
        const auto target =
            origin_ + (std::min(a.parameter_, b.parameter_) + .5 * std::abs(dt)) * direction_;
        const auto m =
            Detail::MinimizePoint(patch_, target, lo + .5 * (hi - lo), lo, hi, bilinear_);
        return m && m->distance_ <= tolerance_;
    }

    /**
     * @brief Joins contiguous coincident solutions and compacts isolated points in place.
     * @param result Candidate points and reusable interval storage.
     */
    void Combine(LineIntersections& result) {
        auto&        ranges  = result.intervals_;
        auto&        points  = result.points_;
        std::size_t  kept    = 0;
        Range        active  = ranges.front();
        const double minimum = 100. * kZero * (interval_ ? interval_->y - interval_->x : 1.);
        const auto   finish  = [&] {
            if (active.first.parameter_ != active.second.parameter_) {
                ranges[kept++] = active;
            } else if (
                points.empty() || active.first.parameter_ - points.back().parameter_ > tolerance_) {
                points.push_back(active.first);
            }
        };
        for (std::size_t i = 1; i < ranges.size(); ++i) {
            auto&      current    = ranges[i];
            const auto difference = [&](const Range& r) {
                const auto diff = glm::abs(active.second.uv_ - r.first.uv_);
                return diff.x + diff.y;
            };
            for (std::size_t j = i + 1;
                 j < ranges.size() &&
                 std::abs(current.first.parameter_ - ranges[j].first.parameter_) < kZero;
                 ++j) {
                if (difference(ranges[j]) < difference(current)) {
                    std::swap(current, ranges[j]);
                }
            }
            if (!Coincident(active.second, current.first)) {
                finish();
                active = current;
            } else if (current.first.parameter_ != current.second.parameter_) {
                if (active.second.parameter_ < current.first.parameter_) {
                    active.second = current.second;
                }
            } else if (std::abs(active.first.parameter_ - current.first.parameter_) >= minimum) {
                active.second = current.first;
                if (active.first.parameter_ > active.second.parameter_) {
                    std::swap(active.first, active.second);
                }
            }
        }
        finish();
        ranges.resize(kept);
    }

    const Surface&           surface_;
    const Detail::RollChart* chart_;
    Detail::TensorEvaluator  patch_;
    Point                    origin_, direction_;
    double                   scale_;
    Point                    vector_;
    double                   length_;
    Point                    unit_;
    double                   tolerance_;
    UV                       low_, high_, naturalLow_, naturalHigh_;
    std::optional<UV>        interval_;
    bool                     ray_;
    bool                     bilinear_;
};
}

/**
 * @brief Solves in ordered Bezier cells and merges repeated boundary intersections.
 * @param surface Full tensor support.
 * @param through Point on the line.
 * @param direction Nonzero direction.
 * @param tolerance World tolerance for proximity and coincidence.
 * @return Isolated hits and coincident intervals or no value on an incomplete solve.
 */
std::optional<LineIntersections>
IntersectSurfaceLine(const Surface& surface, Point through, Point direction, double tolerance) {
    LineIntersections result;
    if (!IntersectSurfaceLine(surface, through, direction, result, tolerance)) {
        return {};
    }
    return result;
}

/**
 * @brief Reuses candidate storage for the sorted and compacted isolated hits.
 * @param surface Full tensor support.
 * @param through Point on the line.
 * @param direction Nonzero direction.
 * @param result Cleared before traversal and on any unresolved rectangle.
 * @param tolerance World tolerance for proximity and coincidence.
 * @return True when the full query was resolved.
 */
bool IntersectSurfaceLine(
    const Surface&     surface,
    Point              through,
    Point              direction,
    LineIntersections& result,
    double             tolerance) {
    return IntersectSurfaceLine(
        surface, SurfaceLineQuery{through, direction, {}, {}, false, tolerance}, result);
}

/**
 * @brief Solves a single constrained query in an owned result buffer.
 * @param surface Bounded tensor support.
 * @param query Line and surface restrictions.
 * @return Hits or no value on failure.
 */
std::optional<LineIntersections> IntersectSurfaceLine(
    const Surface&          surface,
    const SurfaceLineQuery& query) {
    LineIntersections result;
    if (!IntersectSurfaceLine(surface, query, result)) {
        return {};
    }
    return result;
}

/**
 * @brief Validates finite bounds and normalizes the world direction once.
 * @param surface Bounded tensor support.
 * @param query Line and surface restrictions.
 * @param result Reusable caller storage, cleared even on failure.
 * @return True for a completed search including empty results.
 */
bool IntersectSurfaceLine(
    const Surface&          surface,
    const SurfaceLineQuery& query,
    LineIntersections&      result) {
    const auto& [through, direction, bounds, interval, ray, tolerance] = query;
    result.points_.clear();
    result.intervals_.clear();
    if (!surface.ControlNet() || !Detail::Finite(through) || !Detail::Finite(direction) ||
        !(tolerance > 0. && std::isfinite(tolerance))) {
        return false;
    }
    const auto valid = [](UV range) {
        return std::isfinite(range.x) && std::isfinite(range.y) && range.x < range.y &&
               std::isfinite(range.y - range.x);
    };
    if ((bounds && (!valid((*bounds)[0]) || !valid((*bounds)[1]))) ||
        (interval && !valid(*interval))) {
        return false;
    }
    const double length = glm::length(direction);
    const auto   d      = std::isfinite(length) && length > 0. ? std::optional(direction / length)
                                                               : UnitDirection(direction);
    return d && LineSolver(surface, query, *d).Solve(result);
}

/**
 * @brief Intersects a bounded generator in its original unit interval.
 * @param surface Tensor representation of the target roll.
 * @param chart Analytic frame for position evaluation.
 * @param origin First point of the generator.
 * @param derivative Change over the whole unit interval.
 * @param tolerance Positive model-space distance.
 * @return Isolated crossing in the original parameter or no value on ambiguity or failure.
 */
std::optional<LineHit> Detail::IntersectRollSegment(
    const Surface&   surface,
    const RollChart& chart,
    Point            origin,
    Point            derivative,
    double           tolerance) {
    const auto*  net    = surface.ControlNet();
    const double length = glm::length(derivative);
    if (!net || !chart.Supports(*net) || !Finite(origin) || !(length > 0.) ||
        !std::isfinite(length) || !(tolerance > 0.) || !std::isfinite(tolerance)) {
        return {};
    }
    SurfaceLineQuery query{};
    query.through_   = origin;
    query.direction_ = derivative;
    query.interval_  = UV(0., 1.);
    query.tolerance_ = tolerance;
    LineIntersections result;
    if (!LineSolver(surface, query, derivative, &chart).Solve(result) ||
        result.points_.size() != 1 || !result.intervals_.empty()) {
        return {};
    }
    return result.points_.front();
}
}
