/**
 * @file proof-motion.cc
 * @brief Transfers sampled definitions under rigid motion and uniform scaling.
 * @details Adapted from SolidCore motion_deviation, moved_offset_bound and
 * transform_rounding. See solid/NOTICE.
 */

#include "body-motion.h"
#include "proof-definition.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <glm/geometric.hpp>

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

namespace XOS::TS::Solid::Detail {
namespace {

/**
 * @brief Rounds a computed upper endpoint away from the interval interior.
 * @param value Upper estimate.
 * @return Next representable upper endpoint.
 */
double Next(double value) {
    return std::nextafter(value, std::numeric_limits<double>::infinity());
}

/**
 * @brief Applies the relative and absolute widening of cad-geom round_up.
 * @param value Scalar bound after a compound expression.
 * @return Outward rounded upper bound.
 */
double Up(double value) {
    return value + (std::abs(value) * 2.3e-16 + 1.e-300);
}

/**
 * @brief Bounds the absolute error of a dot product relative to a required value.
 * @param a First axis.
 * @param b Second axis.
 * @param target One for squared lengths and zero for orthogonality.
 * @return Upper bound after outward rounding of each nonzero operation.
 */
double Deviation(glm::dvec3 a, glm::dvec3 b, double target) {
    double low = 0., high = 0.;
    for (int i = 0; i < 3; ++i) {
        if (a[i] == 0. || b[i] == 0.) {
            continue;
        }
        const double v  = a[i] * b[i];
        const double lo = -Next(-v), hi = Next(v);
        if (low == 0. && high == 0.) {
            low  = lo;
            high = hi;
        } else {
            low  = -Next(-(low + lo));
            high = Next(high + hi);
        }
    }
    return target == 0. ? std::max(-low, high) : std::max(Next(target - low), Next(high - target));
}

/**
 * @brief Computes the six-operation transformation allowance at the scale of the placed net.
 * @param net Homogeneous source points.
 * @return Model-space allowance weighted by the extremal weight ratio.
 */
double Rounding(const Tensor& net) {
    constexpr auto unit = 3. * std::numeric_limits<double>::epsilon();
    double         lo = std::numeric_limits<double>::infinity(), hi = 0., size = 0.;
    for (auto p : net.controls_) {
        lo   = std::min(lo, p.w);
        hi   = std::max(hi, p.w);
        size = std::max(size, glm::length(glm::dvec3(p) * (1. / p.w)));
    }
    return (unit / (1. - unit)) * (hi / lo) * size;
}
}

/**
 * @brief Applies the placement to the exact definition as well as the sheet.
 * @param net Placed bicubic sheet.
 * @param motion Same stages used for the sheet.
 * @return Sheet whose pending definition follows the motion. Nonuniform deformation
 * retains the pending status without claiming an offset that no longer exists.
 */
Surface ProofDefinition::Placed(const Surface& net, const BodyMotion& motion) const {
    const auto*           source = base_.ControlNet();
    const auto*           fitted = net.ControlNet();
    const ProofDefinition unresolved{{}, distance_, bound_};
    if (!source || !fitted) {
        return unresolved.Bind(net);
    }
    Tensor base = *source;
    double d = distance_, bound = bound_;
    for (const auto& step : motion.Steps()) {
        if (step.identity_) {
            continue;
        }
        const auto f = step.scale_.x;
        if (!(f > 0. && f == step.scale_.y && f == step.scale_.z)) {
            return unresolved.Bind(net);
        }
        const auto   x = step.frame_[0], y = step.frame_[1];
        const double eps =
            Up(3. * std::max({Deviation(x, x, 1.), Deviation(y, y, 1.), Deviation(x, y, 0.)}));
        if (!(eps < 1.)) {
            return unresolved.Bind(net);
        }
        step.MapControls(base.controls_);
        bound =
            Up(f * bound * (1. + eps) + f * std::abs(d) * 3. * eps / (1. - eps) + Rounding(base));
        d *= step.mirror_ ? -f : f;
    }
    bound       = Up(bound + Rounding(*fitted));
    auto placed = Surface::Nurbs(std::move(base));
    if (!placed || !std::isfinite(bound) || !std::isfinite(d)) {
        return unresolved.Bind(net);
    }
    return ProofDefinition{std::move(placed), d, bound}.Bind(net);
}

}
