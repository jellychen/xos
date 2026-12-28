/**
 * @file variable-crossing.h
 * @brief Reconstructs one regular planar crossing and its two rail velocities.
 * @details Adapted from SmFilletSolver::ComputePointValues. See solid/NOTICE.
 */

#ifndef TS_SOLID_BLEND_VARIABLE_CROSSING_H
#define TS_SOLID_BLEND_VARIABLE_CROSSING_H

#include "project-rate.h"
#include "variable-march.h"
#include "variable-trace.h"

namespace XOS::TS::Solid::Detail {

/**
 * @brief A crossing before and after the finite difference correction.
 */
struct VariableCrossing {
    std::array<VariableSupport, 2> supports_;
    glm::dvec3                     tangent_;
    std::array<glm::dvec2, 2>      rates_;
    double                         angle_, distance_;
    std::optional<glm::dvec3>      forward_, backward_;
};

/**
 * @brief Evaluates a regular station from its UVs and law parameter.
 * @param chain Mutable offset charts, radius profile and spine for the entire sequence.
 * @param march Supplies UV positions, bounds, numerical tolerances and initial probe size.
 * @param parameter Spine coordinate of the station.
 * @param direction Trace orientation relative to the cross product of surface normals.
 * @param observe Optional observer for the forward, retry and backward steps.
 * @return Complete station or no value on a singular chart or missing usable direction.
 */
template <class Observer = std::nullptr_t>
[[nodiscard]] std::optional<VariableCrossing> EvaluateVariableCrossing(
    VariableIntersection& chain,
    VariableMarch         march,
    double                parameter,
    double                direction,
    Observer              observe = nullptr) {
#if defined(__clang__)
#pragma clang fp contract(off)
#endif
    if (!(march.step_ > 0.) || !std::isfinite(march.step_) || !std::isfinite(parameter) ||
        std::abs(direction) != 1.) {
        return {};
    }
    const auto law = chain.law_.Evaluate(parameter, chain.interval_, chain.map_, chain.reversed_);
    if (!law) {
        return {};
    }
    chain.radius_ = law->x;
    VariableCrossing result{};
    for (unsigned i = 0; i < 2; ++i) {
        auto&      chart = chain.charts_[i];
        const auto uv    = march.rails_[i].point_;
        if (!ExtendSupport(chart, uv)) {
            return {};
        }
        const auto jet = chart.Evaluate(uv, law->x, chain.signs_[i]);
        if (!jet) {
            return {};
        }
        result.supports_[i] = *jet;
        result.supports_[i].normal_ *= chain.signs_[i];
    }
    const auto& [a, b] = result.supports_;
    result.angle_      = VectorAngle(a.normal_, b.normal_);
    if (result.angle_ > std::numbers::pi / 2.) {
        result.angle_ = std::numbers::pi - result.angle_;
    }
    march.center_        = a.point_;
    march.tangent_       = glm::cross(a.normal_, b.normal_) * direction;
    const double squared = glm::dot(march.tangent_, march.tangent_);
    if (!(squared >= 10000. * 1.e-24)) {
        return {};
    }
    if (std::abs(squared - 1.) > 1.e-24) {
        march.tangent_ /= std::sqrt(squared);
    }
    for (unsigned i = 0; i < 2; ++i) {
        const auto rate = ProjectRate(result.supports_[i], march.tangent_);
        if (!rate) {
            return {};
        }
        march.rails_[i].rate_ = *rate;
    }

    double     distance = march.step_;
    const auto sample   = [&](std::optional<glm::dvec3>& center) {
        march.step_     = distance;
        march.offset_   = *chain.radius_ * chain.signs_[0];
        const auto root = march.Step(chain, parameter, distance, observe);
        if (!root) {
            return false;
        }
        if (root->accepted_) {
            const auto points = chain.OffsetPoints(*root);
            if (!points) {
                return false;
            }
            center = ((*points)[0] + (*points)[1]) / 2.;
        }
        return true;
    };
    if (!sample(result.forward_)) {
        return {};
    }
    /* The retry receives the same step. Only a successful retry changes the backward probe. */
    if (!result.forward_ && distance < 1.e-4) {
        if (!sample(result.forward_)) {
            return {};
        }
        if (result.forward_) {
            distance = 1.e-3;
        }
    }
    distance = -distance;
    if (!sample(result.backward_) || (!result.forward_ && !result.backward_)) {
        return {};
    }
    result.distance_   = std::abs(result.forward_ && result.backward_ ? 2. * distance : distance);
    const auto tangent = VariableDifference(
        result.forward_.value_or(march.center_),
        result.backward_.value_or(march.center_),
        result.distance_);
    if (!tangent) {
        return {};
    }
    result.tangent_ = *tangent;
    for (unsigned i = 0; i < 2; ++i) {
        const auto rate = ProjectRate(result.supports_[i], *tangent);
        if (!rate) {
            return {};
        }
        result.rates_[i] = *rate;
    }
    return result;
}

}

#endif
