/**
 * @file roll-trace.cc
 * @brief Advances the intersection of two orthogonal quarter cylinders.
 * @details Adapted from NVIDIA USD BRep SmSurfaceIntersector and SmSurface. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "roll-trace.h"
#include "roll-tangency.h"
#include "roll-step.h"
#include "roll-correction.h"
#include "solid/query/vector-angle.h"
#include "solid/runtime/work-scope.h"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <vector>

namespace XOS::TS::Solid::Detail {
namespace {
using Point = glm::dvec3;
using UV    = glm::dvec2;

using Anchor               = RollStep::Anchor;
constexpr double TOLERANCE = 4.e-5;
constexpr double DEGREE    = std::numbers::pi / 180.;

/**
 * @brief Tests the two V boundaries with the parameter-scaled zero.
 * @param v Circular coordinate on the unit interval.
 * @return True on either generator.
 */
bool OnGenerator(double v) noexcept {
    return v <= 1.e-12 || 1. - v <= 2.e-12;
}

/**
 * @brief Projects the quarter-circle normal onto the opposite cylinder axis.
 * @param v Polar parameter measured from the common tangent plane.
 * @return Sine of the angle to that plane's normal.
 */
double Sine(double v) noexcept {
    const double u = 1. - v, k = std::numbers::sqrt2 * v * u;
    return (v * v + k) / (u * u + v * v + k);
}

/**
 * @brief Evaluates the cubic used to test the accuracy of one proposed span.
 * @param a First point.
 * @param da First derivative scaled by the chord parameter interval.
 * @param b Second point.
 * @param db Second scaled derivative.
 * @param t Fraction along the interval.
 * @return Hermite interpolant in either parameter or model space.
 */
template <class T>
T Cubic(T a, T da, T b, T db, double t) noexcept {
    const auto c = -3. * a - 2. * da + 3. * b - db;
    const auto d = 2. * a + da - 2. * b + db;
    return a + t * (da + t * (c + t * d));
}

/**
 * @brief Keeps the accepted spatial Hermite data without retaining earlier UV solves.
 */
struct Sample {
    /**
     * @brief World position and unit derivative.
     */
    Point point_, tangent_;

    /**
     * @brief Cumulative chord parameter.
     */
    double time_;
};

/**
 * @brief Tracks the ordered pair and the single known tangency of the stock.
 */
class Trace {
public:

    /**
     * @brief Borrows both charts and records their common endpoint.
     * @param large First support.
     * @param small Second support.
     * @param contact Station on the common plane.
     */
    Trace(const FilletRoll& large, const FilletRoll& small, const RollStation& contact) noexcept
        : large_(large), small_(small), contact_(contact) {
    }

    /**
     * @brief Traces from the side generator to tangency, retrying each rejected span.
     * @param current Initial regular intersection.
     * @param samples Output sequence of ordered Hermite data.
     * @return True only after reaching the common endpoint.
     */
    bool March(RollStation current, std::vector<Sample>& samples) const {
        samples.push_back({current.point_, current.tangent_, 0.});
        double step = 100. * TOLERANCE;
        while (samples.size() < 1366 && !WorkScope::Cancelled()) {
            const double start = samples.back().time_;
            RollStation  next;
            double       chord = 0., time = 0., deviation = 0., angle = 0.;
            bool         clipped = false, done = false;
            const auto   advance = [&]() {
                const auto prediction = current.Predict(step);
                if (!prediction) {
                    return false;
                }
                clipped          = prediction->step_ < step - 1.e-12 * (1. + step);
                const auto trial = Refine(current, *prediction);
                if (!trial) {
                    return false;
                }
                next  = *trial;
                chord = glm::distance(next.point_, current.point_);
                time  = start + chord;
                if (!Accurate(current, next, time - start, deviation, angle)) {
                    return false;
                }
                done = AtEnd(current, next);
                return true;
            };

            bool reduced = false;
            while (!advance()) {
                step /= 1.5;
                if (step < 1.e-10) {
                    return false;
                }
                reduced = true;
            }

            // TraceCurve recomputes the smaller step after growth fails. Reusing the
            // saved trial changes rounding at the next Newton solve.
            if (!reduced && deviation < TOLERANCE / 8. && angle < 5. * DEGREE) {
                while (!clipped && !done) {
                    const double previous = time;
                    step *= 1.5;
                    if (!advance() || time <= previous + 1.e-12) {
                        step /= 1.5;
                        if (!advance()) {
                            return false;
                        }
                        break;
                    }
                }
            }

            if (done) {
                const double end =
                    start + glm::distance(contact_.point_, current.point_) / chord * (time - start);
                if (!(end > start)) {
                    return false;
                }
                if (samples.size() > 1 &&
                    (end - start) / (start - samples[samples.size() - 2].time_) < .1) {
                    samples.pop_back();
                }
                // A singular solve already supplied the limiting tangent. Snapping a
                // regular point instead takes both position and tangent from the contact.
                const auto tangent =
                    next.point_ == contact_.point_ ? next.tangent_ : contact_.tangent_;
                samples.push_back({contact_.point_, tangent, end});
                return true;
            }
            samples.push_back({next.point_, next.tangent_, time});
            current = next;
        }
        return false;
    }

private:

    /**
     * @brief Computes the cosine of the acute angle between the two tangent planes.
     * @param a First roll coordinates.
     * @param b Second roll coordinates.
     * @return Normal overlap on the two perpendicular circular sections.
     */
    double Overlap(UV a, UV b) const noexcept {
        const double u = Sine(std::abs(a.y - contact_.first_.y));
        const double v = Sine(std::abs(b.y - contact_.second_.y));
        return std::sqrt(std::max(0., (1. - u * u) * (1. - v * v)));
    }

    /**
     * @brief Refines a clipped predictor on a generating line or the transverse plane.
     * @param current Last accepted crossing.
     * @param prediction Predicted point on each support.
     * @return Next crossing or terminal tangency, or no value if a shorter step is needed.
     */
    std::optional<RollStation> Refine(const RollStation& current, const RollPrediction& prediction)
        const {
        auto a = prediction.first_, b = prediction.second_;
        for (unsigned pass = 0; pass < 2; ++pass) {
            const bool first = OnGenerator(a.y), second = OnGenerator(b.y);
            // At a transverse boundary the common generator has a single double
            // intersection. A nearly perpendicular normal requires the plane solve.
            if ((first && std::abs(a.y - contact_.first_.y) < .5 &&
                 Sine(std::abs(b.y - contact_.second_.y)) >= std::sin(.05 * DEGREE)) ||
                (second && std::abs(b.y - contact_.second_.y) < .5 &&
                 Sine(std::abs(a.y - contact_.first_.y)) >= std::sin(.05 * DEGREE))) {
                return contact_;
            }
            const auto anchor = first ? Anchor::FIRST : second ? Anchor::SECOND : Anchor::MIDPOINT;
            const auto candidate =
                RollStep::Solve(large_, small_, a, b, current.tangent_, anchor, TOLERANCE);
            if (!candidate) {
                return {};
            }
            a = candidate->first_;
            b = candidate->second_;
            if (!first && !second && (OnGenerator(a.y) || OnGenerator(b.y))) {
                continue;
            }

            const auto hit =
                RollCorrection::Solve(large_, small_, a, b, candidate->normal_, TOLERANCE);
            if (!hit || !hit->accepted_) {
                return {};
            }
            a                    = hit->hit_.first_;
            b                    = hit->hit_.second_;
            const double overlap = Overlap(a, b);
            if (overlap > std::cos(.0001 * DEGREE)) {
                return Singular(a, b, current);
            }
            if (overlap > std::cos(3. * DEGREE)) {
                const auto left  = large_.Predict(current.first_, a),
                           right = small_.Predict(current.second_, b);
                if (left && right) {
                    const auto pair = SolveRollPair(*left, *right, large_.chart_, small_.chart_);
                    if (pair) {
                        return Singular(pair->first_, pair->second_, current);
                    }
                }
            }
            return RollStation::At(large_, small_, a, b);
        }
        return {};
    }

    /**
     * @brief Retains the limiting tangent from the refined curvature frame.
     * @param a First solved coordinates.
     * @param b Second solved coordinates.
     * @param current Preceding crossing.
     * @return Tangency station with a continuous orientation, or no value for a singular frame.
     */
    std::optional<RollStation> Singular(UV a, UV b, const RollStation& current) const noexcept {
        const auto tangent = ContactTangent(large_, small_, a, b, current.tangent_);
        if (!tangent) {
            return {};
        }
        auto result     = contact_;
        result.tangent_ = *tangent;
        return result;
    }

    /**
     * @brief Tests the chord angle and five Hermite samples on both supports.
     * @param a Last accepted crossing.
     * @param b Trial crossing.
     * @param d Interval after accumulating the chord.
     * @param deviation Maximum spatial error on success.
     * @param angle Angle between the endpoint tangents in radians.
     * @return True when both spatial and angular limits are satisfied.
     */
    bool Accurate(
        const RollStation& a,
        const RollStation& b,
        double             d,
        double&            deviation,
        double&            angle) const noexcept {
        if (!(d > 0.) || glm::dot(b.first_ - a.first_, a.first_rate_) < 0.) {
            return false;
        }
        angle = VectorAngle(a.tangent_, b.tangent_);
        if (angle > 20. * DEGREE && d > 1.e-10) {
            return false;
        }
        const auto squared = [](Point p) { return glm::dot(p, p); };
        double     error   = 0.;
        for (unsigned i = 1; i <= 5; ++i) {
            const double t = i / 6.;
            const auto   u = Cubic(a.first_, a.first_rate_ * d, b.first_, b.first_rate_ * d, t);
            const auto   v = Cubic(a.second_, a.second_rate_ * d, b.second_, b.second_rate_ * d, t);
            const auto   c = Cubic(a.point_, a.tangent_ * d, b.point_, b.tangent_ * d, t);
            const auto   m =
                large_.chart_.Point(*large_.surface_.ControlNet(), glm::clamp(u, 0., 1.));
            const auto n =
                small_.chart_.Point(*small_.surface_.ControlNet(), glm::clamp(v, 0., 1.));
            error = std::max({error, squared(m - n), squared(m - c), squared(n - c)});
            if (error > TOLERANCE * TOLERANCE && d > 1.e-10) {
                return false;
            }
        }
        deviation = std::sqrt(error);
        return true;
    }

    /**
     * @brief Tests the known contact against the spatial and both parameter extents.
     * @param a Previous regular station.
     * @param b Trial station on the monotone branch.
     * @return True when the terminal point lies in all three expanded bounds.
     */
    bool AtEnd(const RollStation& a, const RollStation& b) const noexcept {
        if (b.point_ == contact_.point_) {
            return true;
        }
        const double angle = std::acos(Overlap(a.first_, a.second_));
        const double limit = TOLERANCE / std::max(.001, std::tan(angle * .5));
        if (glm::distance(b.point_, contact_.point_) > limit) {
            return false;
        }
        const auto inside = [](UV u, UV v, UV target) {
            const auto delta = glm::abs(u - v);
            return glm::all(glm::lessThanEqual(
                glm::abs(v - target), glm::max(delta, UV(glm::length(delta) / 100.))));
        };
        return inside(a.first_, b.first_, contact_.first_) &&
               inside(a.second_, b.second_, contact_.second_);
    }

    /**
     * @brief Immutable cylinders in descending radius order.
     */
    const FilletRoll &large_, &small_;

    /**
     * @brief Unique endpoint on the common tangent plane.
     */
    RollStation contact_;
};

}

/**
 * @brief Constructs the clamped cubic with triple interior knots in trace order.
 * @param joint Shared endpoints of the two trimmed faces.
 * @param large First roll in decreasing radius order.
 * @param small Second roll in decreasing radius order.
 * @return Completed trim or no value for an unresolved intersection.
 */
std::optional<Curve>
TraceRolls(const FilletMitre& joint, const FilletRoll& large, const FilletRoll& small) {
    const auto start = RollStation::Start(large, small, TOLERANCE);
    if (!start) {
        return {};
    }
    const auto contact = RollContact(large, small);
    if (!contact || glm::distance(joint.Contact(), contact->point_) > TOLERANCE ||
        glm::distance(joint.SplitPoint(), start->point_) > TOLERANCE) {
        return {};
    }

    std::vector<Sample> samples;
    samples.reserve(24);
    if (!Trace(large, small, *contact).March(*start, samples)) {
        return {};
    }
    samples.front().point_ = joint.SplitPoint();
    samples.back().point_  = joint.Contact();

    const auto              count = 3 * samples.size() - 2;
    std::vector<double>     knots(4, 0.);
    std::vector<glm::dvec4> controls;
    controls.reserve(count);
    knots.reserve(count + 4);
    controls.emplace_back(samples.front().point_, 1.);
    for (std::size_t i = 1; i < samples.size(); ++i) {
        const auto&  a = samples[i - 1];
        const auto&  b = samples[i];
        const double d = b.time_ - a.time_;
        controls.emplace_back(a.point_ + (a.tangent_ * d) / 3., 1.);
        controls.emplace_back(b.point_ - (b.tangent_ * d) / 3., 1.);
        controls.emplace_back(b.point_, 1.);
        knots.insert(knots.end(), 3, b.time_);
    }
    knots.push_back(samples.back().time_);
    auto basis = Basis::Adopt(3, std::move(knots));
    return basis ? Curve::FromEuclidean(std::move(*basis), std::move(controls)) : std::nullopt;
}

}
