/**
 * @file tensor-tangents.cc
 * @brief Recovers short first derivatives for bounded face queries.
 * @details Adapted from SmBSplineSurfaceNLib.cpp in NVIDIA USD BRep v1.0.1. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "tensor-evaluator.h"

#include <algorithm>
#include <cmath>
#include <glm/common.hpp>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid::Detail {

/**
 * @brief Follows SmBSplineSurface::Evaluate with both tangent recovery flags enabled.
 * @param uv Parameters inside the natural domain of the tensor.
 * @param lower Per-axis lower limits at interior knots.
 * @return Jet with the reference tangent magnitudes, absent when recovery fails.
 */
std::optional<SurfaceJet> TensorEvaluator::NonzeroTangents(
    glm::dvec2 uv,
    glm::bvec2 lower) noexcept {
    const auto a = tensor_.basis_[0].Range(), b = tensor_.basis_[1].Range();
    if (!std::isfinite(uv.x) || !std::isfinite(uv.y)) {
        return {};
    }
    uv       = glm::clamp(uv, glm::dvec2(a.x, b.x), glm::dvec2(a.y, b.y));
    auto jet = Extrapolate(uv.x, uv.y, true, lower);
    if (!jet) {
        return {};
    }
    const auto   p     = glm::abs(jet->point_);
    const double limit = 10. * 1.e-12 * (1. + std::max({p.x, p.y, p.z}));
    const double u = glm::length(jet->du_), v = glm::length(jet->dv_);
    if (u >= limit && v >= limit) {
        return jet;
    }

    /*
     * A short tangent first takes the mixed direction, then its own
     * second derivative. Orient it toward the natural domain midpoint.
     */
    const bool   right = uv.x > (a.x + a.y) * .5, upper = uv.y > (b.x + b.y) * .5;
    const double length  = 1.1 * limit;
    const double mixed   = glm::length(jet->duv_);
    const auto   recover = [&](glm::dvec3& tangent, glm::dvec3 second, bool flip, bool mixedFlip) {
        const double norm = mixed > limit ? mixed : glm::length(second);
        if (!(norm > limit)) {
            return false;
        }
        tangent = (mixed > limit ? jet->duv_ : second) * (length / norm);
        if (mixed > limit ? mixedFlip : flip) {
            tangent = -tangent;
        }
        return true;
    };

    /*
     * The original helper returns the result for the last deficient axis.
     */
    bool ok = true;
    if (u < limit) {
        ok = recover(jet->du_, jet->duu_, right, upper);
    }
    if (v < limit) {
        ok = recover(jet->dv_, jet->dvv_, upper, right);
    }
    if (ok) {
        return jet;
    }

    /*
     * Probe the longer direction first and then the four diagonals in order.
     * Raw samples cannot recursively enter tangent recovery.
     */
    for (double step = 1.e-5 / 10.; step < .1;) {
        step *= 10.;
        const glm::dvec2 along =
            u < v ? glm::dvec2(0., upper ? -step : step) : glm::dvec2(right ? -step : step, 0.);
        const glm::dvec2 offsets[]{
            along, { step,  step},
             {-step, -step},
             {-step,  step},
             { step, -step}
        };
        for (const auto offset : offsets) {
            const auto trial  = glm::clamp(uv + offset, glm::dvec2(a.x, b.x), glm::dvec2(a.y, b.y));
            const auto nearby = Evaluate(trial.x, trial.y, false);
            if (!nearby) {
                continue;
            }
            const auto du = glm::length(nearby->du_), dv = glm::length(nearby->dv_);
            if (du >= limit && dv >= limit) {
                if (u < limit) {
                    jet->du_ = (nearby->du_ / du) * length;
                }
                if (v < limit) {
                    jet->dv_ = (nearby->dv_ / dv) * length;
                }
                return jet;
            }
        }
    }
    return {};
}

}
