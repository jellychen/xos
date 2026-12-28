/**
 * @file fillet-mitre.cc
 * @brief Marches a common cubic trim on two perpendicular circular fillets.
 * @details Specializes SmSurfaceIntersector::TraceCurve, TestSpanAccuracy and FlushCurve
 * for orthogonal circular cylinders. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "fillet-mitre.h"
#include "roll-correction.h"
#include "roll-step.h"

#include "solid/nurbs/solve-small.h"

#include "solid/query/vector-angle.h"
#include "solid/runtime/work-scope.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <numbers>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid::Detail {
namespace {
using Point = glm::dvec3;
using Pair  = glm::dvec2;

/**
 * @brief Native two-point intersection distance and angle limits, in model units and radians.
 */
constexpr double kTolerance = 4.e-5;
constexpr double kAngle     = std::numbers::pi / 9.;

/**
 * @brief One corrected intersection point, expressed in the two quarter-circle charts.
 */
struct Station {
    /**
     * @brief Position relative to the common contact and unit tangent in trace order.
     * The third coordinate increases into the solid.
     */
    Point point_, tangent_;

    /**
     * @brief Rational quadrant coordinates and their derivatives per unit chord length.
     */
    Pair u_, speed_;

    /**
     * @brief Accumulated chord parameter from the split vertex.
     */
    double t_ = 0.;
};

/**
 * @brief Evaluates a rational quadratic quarter-circle from the side normal to the top normal.
 * @param u Parameter in the closed unit interval.
 * @return Cosine and sine of the swept angle.
 */
Pair Quadrant(double u) noexcept {
    const double a = 1. - u, cross = std::numbers::sqrt2 * a * u;
    return Pair{a * a + cross, u * u + cross} / (a * a + cross + u * u);
}

/**
 * @brief Converts angular speed into rational quadrant parameter speed.
 * @param u Unit quadrant parameter.
 * @param rate Angular speed per model unit.
 * @return Derivative of the rational parameter along the intersection.
 */
double Speed(double u, double rate) noexcept {
    const double a = 1. - u;
    return rate * (a * a + std::numbers::sqrt2 * a * u + u * u) / std::numbers::sqrt2;
}

/**
 * @brief Evaluates the common branch at a known small-cylinder coordinate.
 * @details The two height equations eliminate both generator coordinates and the
 * large quadrant coordinate. The limiting tangent is finite at the double contact.
 * @param joint Perpendicular roll geometry.
 * @param u Small roll quadrant parameter.
 * @return Exact station in the local normal frame.
 */
Station At(const FilletMitre& joint, double u) noexcept {
    const auto   ray = Quadrant(u);
    const double r = joint.small_, radius = joint.large_;
    const double y         = r * ray.x;
    const double z         = y * ray.x / (1. + ray.y);
    const double x         = std::sqrt(z * (2. * radius - z));
    const double slope     = std::sqrt((1. + ray.y) / (r * (2. * radius - z)));
    const Point  tangent   = glm::normalize(Point{-(radius - z) * slope, -ray.y, -ray.x});
    const double a         = (radius - z) / (radius - z + (x + z) / std::numbers::sqrt2);
    const double largeRate = -((radius - z) * tangent.x + x * tangent.z) / (radius * radius);
    const double smallRate = -(ray.y * tangent.y + ray.x * tangent.z) / r;
    return {
        {x, y, z},
        tangent, {a, u},
        {Speed(a, largeRate), Speed(u, smallRate)}
    };
}

/**
 * @brief Checks for a coordinate plane whose in-plane coordinates are model coordinates.
 * @param n Outward normal of the stock face.
 * @return True for a signed coordinate axis.
 */
bool CoordinatePlane(Point n) noexcept {
    // Normalizing a coordinate vector need not give a magnitude of exactly one.
    return (n.x != 0.) + (n.y != 0.) + (n.z != 0.) == 1;
}

/**
 * @brief Applies SmMath's decimal cleanup in the support plane before rebuilding a rail.
 * @param x Original signed plane coordinate.
 * @return First matching decimal prefix or the unchanged coordinate.
 */
double CleanRailCoordinate(double x) noexcept {
    double rounded   = std::floor(x);
    double fraction  = x - rounded;
    double increment = 1.;
    double tolerance = 1.e-12 * (1. + std::abs(x));
    for (int i = 0; i < 4; ++i) {
        if (1. - fraction < tolerance) {
            return rounded + increment;
        }
        if (fraction < tolerance) {
            return rounded;
        }
        increment *= .1;
        fraction *= 10.;
        tolerance *= 10.;
        const double digit = std::floor(fraction);
        fraction -= digit;
        rounded += digit * increment;
    }
    return x;
}

/**
 * @brief Converts a clipped predictor between a local quadrant and an extended roll chart.
 */
struct RailFrame {
    /**
     * @brief Outward normal to the end face, generator length and section orientation.
     */
    Point  generator_;
    double length_;
    bool   reversed_;

    /**
     * @brief Returns a right-angle roll built from the two cleaned contact lines.
     * @param corner Original stock vertex.
     * @param side Outer face of the roll.
     * @param common Plane shared by both rolls.
     * @param radius Radius on both contact lines.
     * @return Reconstructed analytic cylinder or no value for collapsed rails.
     */
    std::optional<FilletRoll> Build(Point corner, Point side, Point common, double radius) const {
        const auto axis  = glm::abs(generator_);
        const auto end   = corner - length_ * generator_;
        const auto start = glm::dot(corner, axis);
        const auto line  = [&](Point face) {
            const auto direction = glm::abs(face);
            const auto offset    = glm::dot(corner, direction);
            const auto depth = CleanRailCoordinate(offset - (face == direction ? radius : -radius));
            const auto origin = corner + (depth - offset) * direction;
            const auto a      = origin + (CleanRailCoordinate(start) - start) * axis;
            const auto b      = origin + (CleanRailCoordinate(glm::dot(end, axis)) - start) * axis;
            return generator_ == axis ? FilletRoll::Segment{b, a} : FilletRoll::Segment{a, b};
        };
        const auto normal = reversed_ ? side : common;
        const auto first  = line(reversed_ ? common : side);
        const auto second = line(normal);
        return FilletRoll::Create(
            {first[0] - radius * normal, first[1] - radius * normal}, first, second);
    }

    /**
     * @brief Converts a rational quadrant coordinate in either direction.
     * @param s Parameter before reflection.
     * @return Corresponding parameter on the other chart.
     */
    double Arc(double s) const noexcept {
        return reversed_ ? 1. - s : s;
    }

    /**
     * @brief Places the original generator in the middle half of the extended chart.
     * @param depth Inward distance from the stock vertex along the generator.
     * @param arc Rational quadrant coordinate.
     * @return Parameter pair for the four-variable intersection.
     */
    Pair Predict(double depth, double arc) const noexcept {
        const auto offset = depth / (2. * length_);
        return {generator_ == glm::abs(generator_) ? .75 - offset : .25 + offset, Arc(arc)};
    }
};

/**
 * @brief Follows the prescribed plane solve and both distance corrections at a clipped step.
 * @param joint Cylinder pair on coordinate planes.
 * @param a Previous regular station.
 * @param u Predicted local quadrant parameters.
 * @param along Predicted position in the local contact frame.
 * @param first True when the large roll anchors the plane.
 * @return Local quadrant coordinates or no value to retry with a smaller step.
 */
std::optional<Pair>
CorrectBoundary(const FilletMitre& joint, const Station& a, Pair u, Point along, bool first) {
    const auto reverses = [&](Point side, Point generator) {
        return glm::dot(glm::cross(side, joint.common_), glm::abs(generator)) < 0.;
    };
    const RailFrame large{joint.inner_, joint.length_, reverses(joint.outer_, joint.inner_)};
    const RailFrame small{joint.outer_, joint.span_, reverses(joint.inner_, joint.outer_)};
    const auto      x = large.Build(joint.corner_, joint.outer_, joint.common_, joint.large_);
    const auto      y = small.Build(joint.corner_, joint.inner_, joint.common_, joint.small_);
    if (!x || !y) {
        return {};
    }
    const auto normal =
        a.tangent_.x * joint.outer_ + a.tangent_.y * joint.inner_ - a.tangent_.z * joint.common_;
    const auto p         = large.Predict(joint.small_ - along.y, u.x);
    const auto q         = small.Predict(joint.large_ - along.x, u.y);
    const auto anchor    = first ? RollStep::Anchor::FIRST : RollStep::Anchor::SECOND;
    const auto candidate = RollStep::Solve(*x, *y, p, q, normal, anchor, kTolerance);
    if (!candidate) {
        return {};
    }
    const auto hit = RollCorrection::Solve(
        *x, *y, candidate->first_, candidate->second_, candidate->normal_, kTolerance);
    if (!hit || !hit->accepted_) {
        return {};
    }
    return Pair{large.Arc(hit->hit_.first_.y), small.Arc(hit->hit_.second_.y)};
}

/**
 * @brief Tests whether the clipped predictor can reach the tangency on a boundary.
 * @details The boundary is a straight generator. The other quadrant meets it only
 * at the double contact. SmSurface skips the boundary solve for a normal within
 * 0.05 degrees of perpendicular. In that case solve the constrained Newton system
 * with the plane through the boundary prediction and the native three-hit limit.
 * @param joint Cylinder pair.
 * @param a Previous regular station.
 * @param step Distance to the first chart boundary.
 * @param first True for a hit on the large cylinder.
 * @return Corrected angles or no value if the step needs reducing.
 */
std::optional<Pair>
BoundaryHit(const FilletMitre& joint, const Station& a, double step, bool first) {
    auto u              = a.u_ + a.speed_ * step;
    (first ? u.x : u.y) = 1.;
    if (Quadrant(first ? u.y : u.x).x >= std::sin(std::numbers::pi / 3600.)) {
        return Pair(1.);
    }
    const auto along = a.point_ + step * a.tangent_;
    if (CoordinatePlane(joint.outer_) && CoordinatePlane(joint.inner_) &&
        CoordinatePlane(joint.common_)) {
        return CorrectBoundary(joint, a, u, along, first);
    }

    // A rotated support needs its original UV frame for rail cleanup.
    Pair       interior(1.);
    const auto plane = first ? along.y * a.tangent_.y : along.x * a.tangent_.x;
    const auto R = joint.large_, r = joint.small_;
    Pair       generators{along.x, along.y};

    /*
     * Resolve the two straight coordinates from the linearized circle equations.
     * The remaining equations enforce equal depth and the normal plane. Clamp
     * both angles to the active quadrant before measuring the spatial residual.
     */
    auto     best = std::numeric_limits<double>::infinity();
    unsigned hits = 0;
    for (unsigned trial = 0; trial <= 20; ++trial) {
        const auto   p = Quadrant(u.x), q = Quadrant(u.y);
        const Point  x{R * p.x, generators.y, R * (1. - p.y)};
        const Point  y{generators.x, r * q.x, r * (1. - q.y)};
        const auto   gap    = glm::abs(x - y);
        const double offset = glm::dot(x + y, a.tangent_) - 2. * plane;
        const double error  = gap.x + gap.y + gap.z + std::abs(offset);
        if (error < best) {
            best     = error;
            interior = u;
        }
        if (glm::dot(gap, gap) < 1.e-24 && offset < 1.e-12) {
            return u;
        }
        if (hits > 3) {
            break;
        }
        const auto dx = -R / Speed(u.x, 1.), dy = -r / Speed(u.y, 1.);
        const Pair depth{p.x * dx, q.x * dy};
        const Pair rate{p.y * dx, q.y * dy};
        const auto c   = a.tangent_.x * rate.x + a.tangent_.z * depth.x;
        const auto d   = a.tangent_.y * rate.y;
        const auto det = depth.x * d + depth.y * c;
        if (!(std::abs(det) > 1.e-24)) {
            break;
        }
        const double h         = y.z - x.z;
        const auto   remaining = plane - glm::dot(Point{x.x, y.y, x.z}, a.tangent_);
        const Pair delta{(h * d + depth.y * remaining) / det, (depth.x * remaining - c * h) / det};
        const auto next = u + delta;
        generators      = Pair{x.x, y.y} + rate * delta;
        u               = glm::clamp(next, 0., 1.);
        for (int k = 0; k < 2; ++k) {
            hits += u[k] != next[k] && std::abs(delta[k]) > 1.e-3;
        }
    }
    return best < 4. * kTolerance ? std::optional(interior) : std::nullopt;
}

/**
 * @brief Resolves a possible common normal near the tangency.
 * @details SmSurface::LocalSurfaceSolve starts from the midpoint of an extended
 * UV rectangle. Keep all four columns in the native order so
 * scaled pivoting also applies when the two normals become parallel. A short gap is offset by a
 * unit normal as in SmSSNormalizeENFO.
 * @param joint The two outward radii and local frame.
 * @param a Last accepted station.
 * @param b Regular candidate near the singular endpoint.
 * @return True if the normal solve converges to the common contact.
 */
bool TangentHit(const FilletMitre& joint, const Station& a, const Station& b) {
    using Parameters = glm::dvec4;
    const Parameters from{a.u_, -a.point_.x, -a.point_.y};
    const Parameters to{Pair(1.), a.point_.x - 2. * b.point_.x, a.point_.y - 2. * b.point_.y};
    auto             current = .5 * (from + to);
    const auto       contact = joint.Contact();
    const auto       R = joint.large_, r = joint.small_;
    const auto       distance = [&](Parameters state) {
        const auto  p = Quadrant(state.x), q = Quadrant(state.y);
        const Point x{R * p.x, -state.w, R * (1. - p.y)};
        const Point y{-state.z, r * q.x, r * (1. - q.y)};
        auto        gap = x - y;
        const auto  world =
            glm::abs(contact + x.x * joint.outer_ + x.y * joint.inner_ - x.z * joint.common_);
        if (glm::dot(gap, gap) < 1.e-9 * (1. + std::max({world.x, world.y, world.z}))) {
            const Point normal{p.x, 0., -p.y};
            gap += glm::dot(normal, gap) >= 0. ? normal : -normal;
        }
        return gap;
    };
    const auto equations = [&](Parameters state) {
        const auto gap = distance(state);
        const auto p = Quadrant(state.x), q = Quadrant(state.y);
        return Parameters{gap.x, gap.y, p.y * gap.x + p.x * gap.z, q.y * gap.y + q.x * gap.z};
    };
    const auto sum = [](Parameters f) {
        return std::abs(f.x) + std::abs(f.y) + std::abs(f.z) + std::abs(f.w);
    };
    const auto solve = [&](Parameters state, Parameters f) {
        const auto   gap = distance(state);
        const auto   p = Quadrant(state.x), q = Quadrant(state.y);
        const double sa = 1. / Speed(state.x, 1.), sb = 1. / Speed(state.y, 1.);
        const double u = sa * (p.x * gap.x - p.y * gap.z), v = sb * (q.x * gap.y - q.y * gap.z);
        /*
         * Preserve SmSSNormalizeENFO's (3,2) entry. It uses the length of the
         * second V derivative in the U column as well. Its generator runs over
         * twice the stock length. Its parameter sense follows the directed frame.
         */
        const double h =
            std::copysign(1., glm::dot(glm::cross(joint.outer_, joint.inner_), joint.common_));
        const double                    l = 2. * joint.length_, m = 2. * joint.span_;
        const double                    large = R * sa, small = r * sb;
        const std::array<Parameters, 4> matrix{
            {{-l, 0., 0., -h * small * q.y},
             {0., u - large, h * m * p.y, -small * q.x * p.x},
             {0., -h * large * p.y, m, 0.},
             {h * l * q.y, large * p.x * q.x, small, v + small}}
        };
        const auto d = SolveSmall<4>(matrix, {f.y, h * f.z, f.x, -h * f.w});
        if (!d) {
            return Parameters(0.);
        }
        return Parameters{-h * d->y, h * d->w, -m * d->z, -l * d->x};
    };
    auto     jacobian = current;
    auto     values   = equations(current);
    auto     error = sum(values), best = error;
    unsigned hits = 0;
    for (unsigned i = 0; i < 100 && error > 1.e-13 && hits <= 8; ++i) {
        const auto increment = solve(jacobian, values);
        const auto raw       = current + increment;
        auto       next      = glm::clamp(raw, from, to);
        auto       factor    = 1.;
        for (int j = 0; j < 4; ++j) {
            if (raw[j] != next[j]) {
                hits += std::abs(increment[j]) > 1.e-3 * (to[j] - from[j]);
                if (std::abs(raw[j] - current[j]) > 1.e-12) {
                    factor = std::min(factor, (next[j] - current[j]) / (raw[j] - current[j]));
                }
            }
        }
        /*
         * The native local solver keeps the first clamped Jacobian even if a
         * scaled candidate supplies the next residual and parameter tuple.
         */
        jacobian   = next;
        values     = equations(next);
        auto trial = sum(values);
        if (factor > 0. && factor < 1. - 1.e-12) {
            const auto scaled      = glm::clamp(current + factor * increment, from, to);
            const auto other       = equations(scaled);
            const auto alternative = sum(other);
            if (alternative < trial) {
                next   = scaled;
                trial  = alternative;
                values = other;
            }
        }
        if (next == current ||
            (i > 2 && ((trial >= error && error < 1.e-8) ||
                       (std::abs(trial - error) < error * 1.e-6 && error > 1.e-8)))) {
            break;
        }
        best    = std::min(best, trial);
        current = next;
        error   = trial;
    }
    return best < 1.e-6;
}

/**
 * @brief Checks both generator and angle coordinates in the doubled predictor rectangle.
 * @param a Last accepted station.
 * @param b Candidate on the forward branch.
 * @return True if both rectangles contain the common contact.
 */
bool ContainsContact(const Station& a, const Station& b) noexcept {
    return 2. * b.u_.x - a.u_.x >= 1. && 2. * b.u_.y - a.u_.y >= 1. &&
           2. * b.point_.x <= a.point_.x && 2. * b.point_.y <= a.point_.y;
}

/**
 * @brief Keeps both corrected angles when a clipped prediction returns to the interior.
 * @details Near tangency, projecting the second angle back onto the first cylinder
 * changes the normal cross product enough to change the span accuracy decision.
 * @param joint Geometry of the two supports.
 * @param u Corrected quadrant parameters strictly inside the charts.
 * @return Crossing with the derivatives of both rational coordinates.
 */
Station Crossing(const FilletMitre& joint, Pair u) noexcept {
    const auto   p = Quadrant(u.x), q = Quadrant(u.y);
    const double R = joint.large_, r = joint.small_;
    const Point  position{R * p.x, r * q.x, .5 * (R * (1. - p.y) + r * (1. - q.y))};
    const Point  tangent = glm::normalize(Point{-p.y * q.x, -p.x * q.y, -p.x * q.x});
    const double big     = -(p.y * tangent.x + p.x * tangent.z) / R;
    const double small   = -(q.y * tangent.y + q.x * tangent.z) / r;
    return {
        position, tangent, u, {Speed(u.x, big), Speed(u.y, small)}
    };
}

/**
 * @brief Predicts a point on both supports and solves the normal-plane intersection.
 * @details As in LocalSurfaceIntersect the plane passes through the mean of both surface
 * predictions. The monotone quadrant bounds the Newton correction at the tangent endpoint.
 * @param joint Perpendicular roll geometry.
 * @param a Last accepted intersection point.
 * @param step Trial distance in model units.
 * @return Next station or no value if the correction leaves the forward branch.
 */
std::optional<Station> Advance(const FilletMitre& joint, const Station& a, double step) {
    const auto guess  = a.u_ + step * a.speed_;
    const auto finish = [&] {
        auto b = At(joint, 1.);
        b.t_   = a.t_ + glm::distance(a.point_, b.point_);
        return b;
    };
    const auto correct = [&](Station b) {
        if ((1. - b.point_.z / joint.large_) * (1. - b.point_.z / joint.small_) >
                std::cos(std::numbers::pi / 60.) &&
            ContainsContact(a, b) && TangentHit(joint, a, b)) {
            return finish();
        }
        b.t_ = a.t_ + glm::distance(a.point_, b.point_);
        return b;
    };
    if (guess.x >= 1. || guess.y >= 1.) {
        const auto bounds = (Pair(1.) - a.u_) / a.speed_;
        const auto u = BoundaryHit(joint, a, std::min(bounds.x, bounds.y), bounds.x < bounds.y);
        if (!u) {
            return {};
        }
        if (u->x == 1. || u->y == 1.) {
            return finish();
        }
        return correct(Crossing(joint, *u));
    }

    /*
     * Each surface has one rational coordinate and one straight generator.
     * Predict both coordinates with their respective tangent components.
     */
    const auto  big = Quadrant(guess.x), small = Quadrant(guess.y);
    const auto  along = a.point_ + step * a.tangent_;
    const Point p{joint.large_ * big.x, along.y, joint.large_ * (1. - big.y)};
    const Point q{along.x, joint.small_ * small.x, joint.small_ * (1. - small.y)};
    const auto  center = (p + q) * .5;
    if (glm::dot(center, a.tangent_) >= 0.) {
        return {};
    }
    double u = guess.y;
    for (unsigned i = 0; i < 30; ++i) {
        if (!(u > a.u_.y && u <= 1.)) {
            return {};
        }
        const auto   b     = At(joint, u);
        const double error = glm::dot(b.point_ - center, a.tangent_);
        if (std::abs(error) <= 1.e-13 * (1. + joint.small_)) {
            return correct(b);
        }
        const double direction = glm::dot(b.tangent_, a.tangent_);
        if (!(direction > 0.)) {
            return {};
        }
        u -= error * b.speed_.y / direction;
    }
    return {};
}

/**
 * @brief Evaluates one cubic Hermite span in normalized local coordinates.
 * @param a Initial position.
 * @param da Initial derivative scaled by the chord length.
 * @param b Terminal position.
 * @param db Terminal derivative scaled by the chord length.
 * @param t Fraction of the chord interval.
 * @return Position at the requested fraction.
 */
template <class T>
T Hermite(T a, T da, T b, T db, double t) noexcept {
    const auto c = -3. * a - 2. * da + 3. * b - db;
    const auto d = 2. * a + da - 2. * b + db;
    return a + t * (da + t * (c + t * d));
}

/**
 * @brief Tests both UV traces against the spatial cubic at the five native stations.
 * @param joint Perpendicular roll data.
 * @param a Start station.
 * @param b End station.
 * @param grow Receives the intersector's low-deviation growth decision.
 * @return True for a forward step within both angle and distance limits.
 */
bool Accurate(const FilletMitre& joint, const Station& a, const Station& b, bool& grow) {
    const double angle = VectorAngle(a.tangent_, b.tangent_);
    const double d     = b.t_ - a.t_;
    if (!(angle <= kAngle && d > 0. && b.u_.x > a.u_.x && b.u_.y > a.u_.y)) {
        return false;
    }
    double peak = 0.;
    for (unsigned i = 1; i <= 5; ++i) {
        const double f   = i / 6.;
        const auto   u   = Hermite(a.u_, d * a.speed_, b.u_, d * b.speed_, f);
        const auto   p   = Hermite(a.point_, d * a.tangent_, b.point_, d * b.tangent_, f);
        const auto   big = Quadrant(u.x), small = Quadrant(u.y);
        const Point  q{joint.large_ * big.x, p.y, joint.large_ * (1. - big.y)};
        const Point  r{p.x, joint.small_ * small.x, joint.small_ * (1. - small.y)};
        const double error =
            std::max({glm::distance(p, q), glm::distance(p, r), glm::distance(q, r)});
        if (!(error <= kTolerance)) {
            return false;
        }
        peak = std::max(peak, error);
    }
    grow = peak < kTolerance / 8. && angle < kAngle / 4.;
    return true;
}

/**
 * @brief Advances until the tangent endpoint using the native 1.5 step adjustment.
 * @param joint Geometry of both cylinders.
 * @param stations Receives the ordered and bounded chord sequence.
 * @return False on nonconvergence, cancellation or a curve beyond the shell's pole budget.
 */
bool March(const FilletMitre& joint, std::vector<Station>& stations) {
    double step = 100. * kTolerance;
    stations.push_back(At(joint, 0.));
    const auto clipped = [](const Station& start, double distance) {
        const auto p = start.u_ + start.speed_ * distance;
        return p.x >= 1. || p.y >= 1.;
    };
    while (stations.size() < 1366 && !WorkScope::Cancelled()) {
        const auto& a    = stations.back();
        bool        grow = false, reduced = false;
        auto        b = Advance(joint, a, step);
        while (!b || !Accurate(joint, a, *b, grow)) {
            step /= 1.5;
            if (step < 1.e-12) {
                return false;
            }
            reduced = true;
            b       = Advance(joint, a, step);
        }
        if (grow && !reduced) {
            while (b->u_.y < 1. && !clipped(a, step)) {
                const double next  = step * 1.5;
                const auto   trial = Advance(joint, a, next);
                if (!trial || !Accurate(joint, a, *trial, grow)) {
                    break;
                }
                b    = trial;
                step = next;
            }
        }
        /*
         * TestPoint scales the spatial tolerance by the half angle of the
         * two tangent planes. Along this monotone branch the nearest point
         * of the accepted span to the contact is its last station.
         */
        if (b->u_.y < 1. && ContainsContact(a, *b)) {
            const double cosAngle =
                (1. - a.point_.z / joint.large_) * (1. - a.point_.z / joint.small_);
            const double tol =
                kTolerance / std::max(.001, std::sqrt((1. - cosAngle) / (1. + cosAngle)));
            if (glm::length(b->point_) <= tol) {
                const auto d = b->t_ - a.t_;
                const auto t =
                    a.t_ + glm::length(a.point_) / glm::distance(a.point_, b->point_) * d;
                b     = At(joint, 1.);
                b->t_ = t;
            }
        }
        stations.push_back(*b);
        if (b->u_.y == 1.) {
            return true;
        }
    }
    return false;
}

}

/**
 * @brief Meets the two straight rails on the common plane.
 * @return Contact at the tangential end of the intersection.
 */
glm::dvec3 FilletMitre::Contact() const noexcept {
    return corner_ - large_ * outer_ - small_ * inner_;
}

/**
 * @brief Intersects the smaller side rail with the outer fillet cylinder.
 * @return Position of the side-to-intersection transition.
 */
glm::dvec3 FilletMitre::SplitPoint() const noexcept {
    const double run = std::sqrt(small_ * (2. * large_ - small_));
    return corner_ - (large_ - run) * outer_ - small_ * common_;
}

/**
 * @brief Constructs the retained portion of the large circular section.
 * @return A positive-weight circular arc or no value on failure.
 */
std::optional<Curve> FilletMitre::SideArc() const {
    const auto   center = corner_ - large_ * (outer_ + common_);
    const double angle  = std::asin((large_ - small_) / large_);
    return Curve::Arc(center, large_ * outer_, glm::cross(outer_, common_), angle);
}

/**
 * @brief Converts the accepted points and tangents to a common piecewise cubic B-spline.
 * @return The complete clamped edge in increasing march order, or no value on failure.
 */
std::optional<Curve> FilletMitre::Trace() const {
    if (!(large_ > small_ && small_ > 0. && span_ > 0. && length_ > 0.)) {
        return {};
    }
    std::vector<Station> stations;
    stations.reserve(24);
    if (!March(*this, stations)) {
        return {};
    }

    /*
     * FlushCurve absorbs a short terminal section into its predecessor.
     * The complete curve still has to pass the shell's radial error check.
     */
    const auto n = stations.size();
    if (n > 2 &&
        (stations[n - 1].t_ - stations[n - 2].t_) / (stations[n - 2].t_ - stations[n - 3].t_) <
            .1) {
        stations[n - 2] = stations.back();
        stations.pop_back();
    }
    const auto contact = Contact();
    const auto vector  = [&](Point p) { return p.x * outer_ + p.y * inner_ - p.z * common_; };
    std::vector<double>     knots(4, 0.);
    std::vector<glm::dvec4> controls;
    const auto              count = 3 * stations.size() - 2;
    controls.reserve(count);
    knots.reserve(count + 4);
    controls.emplace_back(SplitPoint(), 1.);
    for (std::size_t i = 1; i < stations.size(); ++i) {
        const auto& a = stations[i - 1];
        const auto& b = stations[i];
        const auto  d = b.t_ - a.t_;
        const auto  p = Point(controls.back());
        const auto  q = contact + vector(b.point_);
        controls.emplace_back(p + (vector(a.tangent_) * d) / 3., 1.);
        controls.emplace_back(q - (vector(b.tangent_) * d) / 3., 1.);
        controls.emplace_back(q, 1.);
        knots.insert(knots.end(), 3, b.t_);
    }
    knots.push_back(stations.back().t_);
    auto basis = Basis::Adopt(3, std::move(knots));
    return basis ? Curve::FromEuclidean(std::move(*basis), std::move(controls)) : std::nullopt;
}

}
