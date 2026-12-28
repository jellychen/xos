/**
 * @file roll-station.cc
 * @brief Reconstructs and advances a regular point on two cylindrical fillets.
 * @details Adapted from SmCone, SmSurfaceIntersector, SmGeomUtility and SmExtent2d.
 * See solid/NOTICE.
 */
#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "roll-station.h"
#include "project-rate.h"

#include "solid/affine/orthogonal.h"
#include "solid/nurbs/homogeneous.h"
#include "solid/query/roll-chart.h"
#include "solid/surface/tensor-evaluator.h"

#include <algorithm>
#include <cmath>

namespace XOS::TS::Solid::Detail {
namespace {
using Point = glm::dvec3;
using UV    = glm::dvec2;

/**
 * @brief Locates the side of the small section perpendicular to the large roll axis.
 * @param large Roll defining the direction of the small side normal.
 * @param small Section to orient.
 * @return True if the trace enters the small chart at its minimum V.
 */
bool Increasing(const FilletRoll& large, const FilletRoll& small) noexcept {
    const auto& frame = small.chart_.cylinder_;
    return std::abs(glm::dot(frame.du_, large.chart_.axis_)) >
           std::abs(glm::dot(frame.dv_, large.chart_.axis_));
}

/**
 * @brief Applies SmExtent2d::ClipLine2d to a positive step on the unit square.
 * @param uv Coordinates of the current station.
 * @param rate Velocity in its chart.
 * @param step Trial distance before clipping this chart.
 * @return Shortened distance, zero when already moving out of the domain.
 */
double ClipStep(UV uv, UV rate, double step) noexcept {
    for (int i = 0; i < 2; ++i) {
        // SmTol::GetScaledZero uses the larger scale of the point and boundary.
        const double zero = 1.e-12 * (1. + std::abs(uv[i]));
        if ((std::abs(uv[i]) <= zero && rate[i] < -1.e-10) ||
            (std::abs(uv[i] - 1.) <= std::max(2.e-12, zero) && rate[i] > 1.e-10)) {
            return 0.;
        }
    }
    for (int i = 0; i < 2; ++i) {
        const double p = uv[i] + step * rate[i];
        if (p < -1.e-10 || p > 1. + 1.e-10) {
            const double edge = p < 0. ? 0. : 1.;
            step              = step * (edge - uv[i]) / (p - uv[i]);
        }
    }
    return step;
}

}

/**
 * @brief Builds the parameterized generator and intersects the ordered Bezier leaves.
 * @details SmCone::CreateIsoParametricCurve normalizes the direction twice. Keep the
 * physical interval until after the solve to recover the parameter on the small roll.
 * @param large First cylinder, with the larger radius.
 * @param small Second cylinder, supplying a boundary generator.
 * @param tolerance Positive distance for the local solve.
 * @return Directed crossing or no value outside the regular orthogonal case.
 */
std::optional<RollStation>
RollStation::Start(const FilletRoll& large, const FilletRoll& small, double tolerance) {
    const auto* x = large.surface_.ControlNet();
    const auto* y = small.surface_.ControlNet();
    if (!x || !y || !(tolerance > 0.) || !std::isfinite(tolerance) || !large.chart_.Supports(*x) ||
        !small.chart_.Supports(*y) || !(large.chart_.radius_ > small.chart_.radius_) ||
        std::abs(glm::dot(large.chart_.axis_, small.chart_.axis_)) > 1.e-10) {
        return {};
    }

    const bool     forward = Increasing(large, small);
    const unsigned side    = forward ? 0 : 4;
    const auto     pole    = [&](unsigned i) {
        const auto& p = y->controls_[i];
        return Point(p) / p.w;
    };
    const auto   a = pole(side), b = pole(side + 1);
    Point        direction = b - a;
    const auto&  chart     = small.chart_;
    const double width     = glm::length(direction);
    const double height    = glm::dot(direction, chart.axis_);
    if (!(height > 1.e-12)) {
        return {};
    }
    const double scale = width / height;
    direction /= width;
    const double lo   = glm::dot(a - chart.cylinder_.origin_, chart.axis_);
    const double hi   = glm::dot(b - chart.cylinder_.origin_, chart.axis_);
    const auto   base = a - (scale * lo) * direction;
    direction /= glm::length(direction);
    const auto origin     = base + (lo * scale) * direction;
    const auto derivative = direction * scale * (hi - lo);
    const auto hit =
        IntersectRollSegment(large.surface_, large.chart_, origin, derivative, tolerance);
    if (!hit) {
        return {};
    }
    return At(large, small, hit->uv_, {hit->parameter_, forward ? 0. : 1.});
}

/**
 * @brief Evaluates analytic positions and derives both UV rates from the rational patches.
 * @param large Larger roll.
 * @param small Smaller roll.
 * @param a First chart coordinates.
 * @param b Second chart coordinates.
 * @return Station oriented toward contact, or no value when the normal cross is singular.
 */
std::optional<RollStation>
RollStation::At(const FilletRoll& large, const FilletRoll& small, UV a, UV b) noexcept {
    const auto* x      = large.surface_.ControlNet();
    const auto* y      = small.surface_.ControlNet();
    const auto  inside = [](UV uv) { return uv.x >= 0. && uv.x <= 1. && uv.y >= 0. && uv.y <= 1.; };
    if (!x || !y || !large.chart_.Supports(*x) || !small.chart_.Supports(*y) || !inside(a) ||
        !inside(b)) {
        return {};
    }
    const auto first  = TensorEvaluator(*x).NonzeroTangents(a);
    const auto second = TensorEvaluator(*y).NonzeroTangents(b);
    if (!first || !second) {
        return {};
    }
    auto n = glm::cross(first->du_, first->dv_), m = glm::cross(second->du_, second->dv_);
    if (!Unitize(n) || !Unitize(m)) {
        return {};
    }
    auto         tangent     = glm::cross(n, m);
    const auto   orientation = ProjectRate(*second, tangent);
    const double speed       = glm::length(tangent);
    if (!orientation || !(speed >= 1.e-12)) {
        return {};
    }
    if ((orientation->y > 0.) != Increasing(large, small)) {
        // GLM subtracts from +0 for unary minus. Preserve the reference sign on zero.
        tangent *= -1.;
    }
    tangent /= speed;
    const auto du = ProjectRate(*first, tangent), dv = ProjectRate(*second, tangent);
    const auto point = (large.chart_.Point(*x, a) + small.chart_.Point(*y, b)) / 2.;
    if (!du || !dv || !Finite(point)) {
        return {};
    }
    return RollStation{point, tangent, a, b, *du, *dv};
}

/**
 * @brief Clips the two chart tangents before forming either prediction.
 * @param step Trial distance.
 * @return Both clamped coordinates or no value for an invalid or stalled iteration.
 */
std::optional<RollPrediction> RollStation::Predict(double step) const noexcept {
    if (!(step > 0.) || !std::isfinite(step)) {
        return {};
    }
    step = ClipStep(first_, first_rate_, step);
    step = ClipStep(second_, second_rate_, step);
    if (!(step > 1.e-12) || !std::isfinite(step)) {
        return {};
    }
    return RollPrediction{
        glm::clamp(first_ + step * first_rate_, 0., 1.),
        glm::clamp(second_ + step * second_rate_, 0., 1.),
        step};
}

}
