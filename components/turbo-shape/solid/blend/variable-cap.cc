/**
 * @file variable-cap.cc
 * @brief Marches a planar terminal section of a normalized fillet.
 * @details Specializes SmSurfaceIntersector::TraceCurve, ComputeNextPoint and
 * TestSpanAccuracy for a constant-U crossing. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "variable-cap.h"

#include "variable-trace.h"
#include "solid/query/vector-angle.h"
#include "solid/runtime/work-scope.h"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid::Detail {
namespace {

using Point   = glm::dvec3;
using Pair    = glm::dvec2;
using Station = IntersectionStation;

constexpr double kAngle = 30. * (std::numbers::pi / 180.);
constexpr double kZero  = 1.e-12;

/**
 * @brief Evaluates a cubic in the power basis used by SmHermiteCurve.
 * @tparam T Scalar parameter or spatial point.
 * @param a Initial position.
 * @param da Scaled initial derivative.
 * @param b Final position.
 * @param db Scaled final derivative.
 * @param t Normalized parameter.
 * @return Position at the requested fraction.
 */
template <class T>
T Hermite(T a, T da, T b, T db, double t) {
    const auto c = -3. * a - 2. * da + 3. * b - db;
    const auto d = 2. * a + da - 2. * b + db;
    return a + t * (da + t * (c + t * d));
}

/**
 * @brief Exact terminal section and its two perpendicular contact axes in model units.
 */
struct Cap {
    /**
     * @brief Borrowed constant-U curve.
     */
    const Curve& arc_;
    /**
     * @brief Plane origin and unit axes pointing to the section endpoints.
     */
    Point origin_, x_, y_;
    /**
     * @brief Fixed band parameter and terminal V.
     */
    double u_, end_;

    /**
     * @brief Resolves a vector in the cap's orthonormal frame.
     * @param p Model vector.
     * @return Two planar components.
     */
    Pair Drop(Point p) const {
        return {glm::dot(p, x_), glm::dot(p, y_)};
    }

    /**
     * @brief Computes the unit tangent and both inverse parameter rates.
     * @param v Band coordinate along the crossing.
     * @return Regular crossing or no value for a stationary section.
     */
    std::optional<Station> At(double v) const {
        const auto jet = arc_.Jet(v, 1, true);
        if (!jet) {
            return {};
        }
        const auto speed = glm::length((*jet)[1]);
        if (!(speed > kZero)) {
            return {};
        }
        Station s{};
        s.point_       = (*jet)[0];
        s.velocity_[0] = {0., (end_ == 1. ? 1. : -1.) / speed};
        s.tangent_     = (*jet)[1] * s.velocity_[0].y;
        s.uv_[0]       = {u_, v};
        s.uv_[1]       = Drop(s.point_ - origin_);
        s.velocity_[1] = Drop(s.tangent_);
        return s;
    }

    /**
     * @brief Corrects a trial against the plane normal to the last tangent.
     * @details With constant U, the plane support eliminates both of its unknowns.
     * The remaining scalar equation is the tangent projection of the section.
     * @param a Accepted station.
     * @param step Requested distance before either UV clip.
     * @param clipped Whether a boundary shortened this trial.
     * @return Corrected V, absent when the solve stalls.
     */
    std::optional<double> Correct(const Station& a, double step, bool& clipped) const {
        const auto v = a.uv_[0].y, rate = a.velocity_[0].y;
        auto       t = v + step * rate;
        clipped      = t < -1.e-10 || t > 1. + 1.e-10;
        if (clipped) {
            return end_;
        }
        const auto uv     = a.uv_[1] + step * a.velocity_[1];
        const auto toward = end_ == 1. ? 0 : 1;
        if (uv[toward] <= kZero) {
            clipped = true;
            return end_;
        }
        t          = std::clamp(t, 0., 1.);
        auto plane = a.point_ + step * a.tangent_;
        // A guess on a plane boundary anchors the solve on that support.
        if (std::abs(uv[1 - toward]) > kZero) {
            const auto predicted = arc_.Point(t);
            if (!predicted) {
                return {};
            }
            plane = (plane + *predicted) / 2.;
        }
        for (unsigned i = 0; i < 20; ++i) {
            const auto jet = arc_.Jet(t, 1, true);
            if (!jet) {
                return {};
            }
            const auto offset = glm::dot(a.tangent_, (*jet)[0] - plane);
            if (std::abs(offset) < kZero) {
                return t;
            }
            const auto slope = glm::dot(a.tangent_, (*jet)[1]);
            if (!(std::abs(slope) > kZero)) {
                return {};
            }
            t = std::clamp(t - offset / slope, 0., 1.);
        }
        return {};
    }

    /**
     * @brief Tests the corrected chord and five interior Hermite samples.
     * @details On an affine plane the spatial cubic equals its planar lift.
     * Only the distance to the band section remains.
     * @param a Previous accepted point.
     * @param step Requested forward step.
     * @param grow Whether the small-error test permits larger trials.
     * @return Accepted candidate or no value for a retry.
     */
    std::optional<Station> Trial(const Station& a, double step, bool& grow) const {
        bool       clipped = false;
        const auto v       = Correct(a, step, clipped);
        if (!v || !((*v - a.uv_[0].y) * a.velocity_[0].y > 0.)) {
            return {};
        }
        auto b = At(*v);
        if (!b) {
            return {};
        }
        b->parameter_    = a.parameter_ + glm::distance(a.point_, b->point_);
        const auto d     = b->parameter_ - a.parameter_;
        const auto angle = VectorAngle(a.tangent_, b->tangent_);
        if (!(angle <= kAngle && d > 1.e-10)) {
            return {};
        }
        double peak = 0.;
        for (unsigned i = 1; i <= 5; ++i) {
            const auto t = i / 6.;
            const auto u = Hermite(a.uv_[0].y, d * a.velocity_[0].y, *v, d * b->velocity_[0].y, t);
            const auto point = arc_.Point(std::clamp(u, 0., 1.));
            if (!point) {
                return {};
            }
            const auto gap =
                *point - Hermite(a.point_, d * a.tangent_, b->point_, d * b->tangent_, t);
            const auto error = glm::dot(gap, gap);
            if (!(error <= kVariableApproximation * kVariableApproximation)) {
                return {};
            }
            peak = std::max(peak, error);
        }
        b->deviation_ = std::sqrt(peak);
        grow = !clipped && b->deviation_ < kVariableApproximation / 8. && angle < kAngle / 4.;
        return b;
    }

    /**
     * @brief Retries a failed step or grows a small-error step until the first rejection.
     * @param a Prior station.
     * @param step Persistent trial spacing for the next march iteration.
     * @return Furthest accepted forward candidate or no value on exhaustion.
     */
    std::optional<Station> Advance(const Station& a, double& step) const {
        bool grow = false;
        auto b    = Trial(a, step, grow);
        if (!b) {
            while (!b && (step /= 1.5) >= 1.e-10) {
                b = Trial(a, step, grow);
            }
        } else if (grow) {
            while (b->uv_[0].y != end_) {
                step *= 1.5;
                auto next = Trial(a, step, grow);
                if (!next || next->parameter_ <= b->parameter_ + kZero) {
                    step /= 1.5;
                    break;
                }
                b = next;
            }
        }
        return b;
    }
};

}

std::optional<IntersectionTrace>
VariableCap(const Surface& band, const Curve& arc, Point corner, bool upper) {
    const auto* net = band.ControlNet();
    if (!net || arc.Space().Range() != Pair(0., 1.) || !arc.Space().IsClamped()) {
        return {};
    }
    const auto controls = arc.Controls();
    const auto x = Point(controls.front()) - corner, y = Point(controls.back()) - corner;
    if (!(glm::length(x) > kZero && glm::length(y) > kZero)) {
        return {};
    }
    const Cap cap{
        arc,
        corner,
        glm::normalize(x),
        glm::normalize(y),
        net->basis_[0].Range()[upper ? 1 : 0],
        upper ? 0. : 1.};
    const auto normal = glm::cross(cap.x_, cap.y_);
    if (!(std::abs(glm::dot(cap.x_, cap.y_)) <= 1.e-10)) {
        return {};
    }
    for (const auto& p : controls) {
        if (p.w != 1. || !(std::abs(glm::dot(normal, Point(p) - corner)) <=
                           kZero * (1. + glm::length(Point(p))))) {
            return {};
        }
    }
    std::vector<Station> samples;
    samples.reserve(12);
    auto   point = cap.At(1. - cap.end_);
    double step  = 100. * kVariableApproximation;
    while (point && samples.size() < 5000 && !WorkScope::Cancelled()) {
        const auto jet  = band.Jet(cap.u_, point->uv_[0].y, 1);
        const auto axis = jet ? jet->Normal() : std::nullopt;
        if (!axis) {
            return {};
        }
        const auto angle = VectorAngle(*axis, normal);
        point->angle_    = std::min(angle, std::numbers::pi - angle);
        samples.push_back(*point);
        if (point->uv_[0].y == cap.end_) {
            // The known terminal contact replaces the trial and its interpolation error.
            samples.back().deviation_ = 0.;
            return IntersectionTrace::Build(samples, kVariableApproximation);
        }
        point = cap.Advance(samples.back(), step);
    }
    return {};
}

}
