/**
 * @file roll-tangency.cc
 * @brief Evaluates tangent branches of two orthogonal cylindrical fillets.
 * @details Adapted from NVIDIA USD BRep SmSurface and SmAdvSurfaceIntersector. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "roll-tangency.h"
#include "solid/affine/orthogonal.h"
#include "solid/surface/tensor-evaluator.h"
#include "solid/nurbs/homogeneous.h"

#include <algorithm>
#include <cmath>

namespace XOS::TS::Solid::Detail {
namespace {
using Point = glm::dvec3;
using UV    = glm::dvec2;

/**
 * @brief Principal frame and distance to the two parallel Dupin lines of a cylinder.
 */
struct Section {
    /**
     * @brief Direction along the generator and perpendicular tangent.
     */
    Point axis_, radial_;

    /**
     * @brief Inverse square root of the absolute nonzero principal curvature.
     */
    double width_;
};

/**
 * @brief Evaluates the fundamental forms in the original rational parameterization.
 * @param roll One of the two curved supports.
 * @param uv Station after the final refinement.
 * @return Principal directions and offset, or no value at a degenerate section.
 */
std::optional<Section> Principal(const FilletRoll& roll, UV uv) noexcept {
    const auto* net = roll.surface_.ControlNet();
    if (!net) {
        return {};
    }
    const auto jet = TensorEvaluator(*net).NonzeroTangents(uv);
    if (!jet) {
        return {};
    }
    const auto x = jet->du_, y = jet->dv_;
    auto       normal = glm::cross(x, y);
    if (!Unitize(normal)) {
        return {};
    }

    const double e = glm::dot(x, x), f = glm::dot(x, y), g = glm::dot(y, y);
    const double l = glm::dot(jet->duu_, normal), m = glm::dot(jet->duv_, normal);
    const double n = glm::dot(jet->dvv_, normal), det = e * g - f * f;
    if (!(det > 0.) || e * n == g * l) {
        return {};
    }

    // One principal curvature vanishes. The other changes sign with chart orientation.
    const double gauss = (l * n - m * m) / det, mean = (e * n - 2. * f * m + g * l) / (2. * det);
    const double curvature = std::abs(mean) + std::sqrt(std::max(0., mean * mean - gauss));
    auto         axis      = x - (e * m - f * l) / (e * n - g * l) * y;
    auto         radial    = glm::cross(normal, axis);
    if (!Unitize(radial) || !Unitize(axis) || !(curvature > 0.) || !std::isfinite(curvature)) {
        return {};
    }
    return Section{axis, radial, 1. / std::sqrt(curvature)};
}

/**
 * @brief Locates the common plane and the generator passing through the other axis.
 * @param roll Chart to evaluate.
 * @param other Orthogonal roll defining the contact plane.
 * @return Coordinates of the mutual tangent point on this chart.
 */
UV ContactUV(const FilletRoll& roll, const FilletRoll& other) noexcept {
    const auto&  a     = roll.chart_;
    const auto&  b     = other.chart_;
    const auto   delta = b.cylinder_.origin_ - a.cylinder_.origin_;
    const double u     = glm::dot(a.axis_, delta) / a.length_;
    const bool   end   = std::abs(glm::dot(a.cylinder_.du_, b.axis_)) > .5;
    return {u, end ? 1. : 0.};
}

}

/**
 * @brief Chooses the two signed offsets in the principal frame of the larger roll.
 * @param large First support.
 * @param small Perpendicular second support.
 * @param a First corrected location.
 * @param b Second corrected location.
 * @param incoming Directed tangent at the preceding crossing.
 * @return Unit tangent to the continuing branch if both sections are valid.
 */
std::optional<Point> ContactTangent(
    const FilletRoll& large,
    const FilletRoll& small,
    UV                a,
    UV                b,
    Point             incoming) noexcept {
    const auto x = Principal(large, a), y = Principal(small, b);
    if (!x || !y) {
        return {};
    }
    const double along   = glm::dot(incoming, x->axis_) > 0. ? y->width_ : -y->width_;
    const double across  = glm::dot(incoming, x->radial_) > 0. ? x->width_ : -x->width_;
    auto         tangent = along * x->axis_ + across * x->radial_;
    if (!Unitize(tangent)) {
        return {};
    }
    return tangent;
}

/**
 * @brief Computes the tangent at the common rail and projects it onto both charts.
 * @param large First quarter cylinder.
 * @param small Orthogonal second quarter cylinder.
 * @return Complete station at the unique common generator contact.
 */
std::optional<RollStation> RollContact(const FilletRoll& large, const FilletRoll& small) noexcept {
    const auto  a = ContactUV(large, small), b = ContactUV(small, large);
    const auto* x = large.surface_.ControlNet();
    const auto* y = small.surface_.ControlNet();
    if (!x || !y || !(a.x >= 0. && a.x <= 1. && b.x >= 0. && b.x <= 1.)) {
        return {};
    }
    const auto side = [](const FilletRoll& roll, UV uv) {
        const auto& frame = roll.chart_.cylinder_;
        return uv.y == 1. ? frame.du_ : frame.dv_;
    };
    auto tangent =
        -(std::sqrt(large.chart_.radius_) * side(large, a) +
          std::sqrt(small.chart_.radius_) * side(small, b));
    if (!Unitize(tangent)) {
        return {};
    }
    const auto rate = [&](const Tensor& net, UV uv) -> std::optional<UV> {
        const auto jet = TensorEvaluator(net).NonzeroTangents(uv);
        if (!jet) {
            return {};
        }
        const auto   u = jet->du_, v = jet->dv_;
        const double e = glm::dot(u, u), g = glm::dot(v, v);
        if (!(e > 0. && g > 0.)) {
            return {};
        }
        return UV(glm::dot(tangent, u) / e, glm::dot(tangent, v) / g);
    };
    const auto du = rate(*x, a), dv = rate(*y, b);
    const auto point = (large.chart_.Point(*x, a) + small.chart_.Point(*y, b)) / 2.;
    if (!du || !dv || !Finite(point)) {
        return {};
    }
    return RollStation{point, tangent, a, b, *du, *dv};
}

}
