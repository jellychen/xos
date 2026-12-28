/**
 * @file variable-launch.h
 * @brief Builds the starting station and prescribed markers of a regular open fillet.
 * @details Adapted from SmSurfaceIntersector::DoPointIntersection and TraceCurve. See solid/NOTICE.
 */

#ifndef TS_SOLID_BLEND_VARIABLE_LAUNCH_H
#define TS_SOLID_BLEND_VARIABLE_LAUNCH_H

#include "variable-route.h"

namespace XOS::TS::Solid::Detail {

/**
 * @brief Contact parameters in solver order before evaluating the offset surfaces.
 */
struct VariableConstraint {
    std::array<glm::dvec2, 2> uv_;
    double                    spine_;
};

/**
 * @brief Owned launch data. The path borrows its markers only while tracing.
 */
struct VariableLaunch {
    VariableStride                seed_{};
    std::vector<VariableMarker>   through_;
    std::optional<VariableMarker> end_;
    bool                          extendBefore_{}, reversedAtBoundary_{};

    /**
     * @brief Retrieves the ordered through points and optional terminal point.
     * @return Non-owning view valid until the launch is moved or destroyed.
     */
    [[nodiscard]] VariablePath Path() const& noexcept {
        return {through_, end_ ? &*end_ : nullptr};
    }

    VariablePath Path() const&& = delete;
};

/**
 * @brief Tests the native short UV step against both solver charts.
 * @param rail Initial contact with oriented rate and parameter bounds.
 * @return Whether the proposed direction leaves this chart.
 */
[[nodiscard]] inline bool VariableLeavesChart(const VariableRail& rail) noexcept {
#if defined(__clang__)
#pragma clang fp contract(off)
#endif
    const auto   limit = glm::max(glm::abs(rail.low_), glm::abs(rail.high_));
    const double tol   = 1.e-12 * (1. + std::max(limit.x, limit.y));
    const auto   next  = rail.point_ + (10. * 1.e-6) * rail.rate_;
    return next.x + tol < rail.low_.x || next.x - tol > rail.high_.x ||
           next.y + tol < rail.low_.y || next.y - tol > rail.high_.y;
}

/**
 * @brief Evaluates prescribed stations in input order before selecting the trace direction.
 * @details For regular planar branches with a supplied march direction and at least two
 * constraints. Finite differences at the last target leave the active offsets for tracing.
 * @param chain Scratch geometry including extensions from the preceding solves.
 * @param march Chart bounds, extension factor and solver tolerance.
 * @param constraints Ordered contacts including the initial point.
 * @param direction Requested spatial march direction.
 * @param distance Spatial approximation tolerance of the intersection.
 * @param angle Maximum tangent turn.
 * @param before Whether to continue backwards beyond the first contact.
 * @param after Whether the last contact is a through point instead of the end.
 * @return Oriented launch, absent for a failed or cancelled candidate.
 */
[[nodiscard]] inline std::optional<VariableLaunch> PrepareVariableLaunch(
    VariableIntersection&               chain,
    VariableMarch                       march,
    std::span<const VariableConstraint> constraints,
    glm::dvec3                          direction,
    double                              distance,
    double                              angle,
    bool                                before,
    bool                                after) {
#if defined(__clang__)
#pragma clang fp contract(off)
#endif
    if (constraints.size() < 2 || !(distance > 0.) || !std::isfinite(distance) || !(angle >= 0.) ||
        !std::isfinite(angle) || !std::isfinite(glm::dot(direction, direction))) {
        return {};
    }
    VariableLaunch launch;
    launch.through_.reserve(constraints.size() - (after ? 1 : 2));
    march.step_ = 1.e-5;
    for (std::size_t i = 0; i < constraints.size(); ++i) {
        if (WorkScope::Cancelled()) {
            return {};
        }
        const auto& input = constraints[i];
        for (unsigned j = 0; j < 2; ++j) {
            march.rails_[j].point_ = input.uv_[j];
        }
        const auto sample = EvaluateVariableCrossing(chain, march, input.spine_, 1.);
        if (!sample) {
            return {};
        }
        const auto center = sample->supports_[0].point_;
        if (i == 0) {
            const auto gap = glm::abs(center - sample->supports_[1].point_);
            if (gap.x > distance || gap.y > distance || gap.z > distance ||
                glm::dot(gap, gap) > distance * distance) {
                return {};
            }
            march.center_  = center;
            march.tangent_ = sample->tangent_;
            for (unsigned j = 0; j < 2; ++j) {
                march.rails_[j].rate_ = sample->rates_[j];
            }
            launch.seed_ = {
                {march, input.spine_, 0., sample->angle_},
                1., angle, distance, false
            };
            continue;
        }
        const VariableMarker marker{center, sample->tangent_, input.uv_, input.spine_};
        if (!after && i + 1 == constraints.size()) {
            launch.end_ = marker;
        } else if (std::ranges::none_of(launch.through_, [&](const VariableMarker& other) {
                       const auto a = other.uv_[0] - input.uv_[0], b = other.uv_[1] - input.uv_[1];
                       return glm::dot(a, a) < 1.e-24 && glm::dot(b, b) < 1.e-24;
                   })) {
            launch.through_.push_back(marker);
        }
    }
    auto& seed         = launch.seed_;
    auto& first        = seed.current_.march_;
    first.offset_      = *chain.radius_ * chain.signs_[0];
    first.step_        = 0.;
    const auto reverse = [&] {
        ReverseVariableRoute({&seed.current_, 1});
        seed.direction_ = -seed.direction_;
    };
    if (glm::dot(direction, first.tangent_) < -1.e-12) {
        reverse();
    }
    launch.reversedAtBoundary_ = std::ranges::any_of(first.rails_, VariableLeavesChart);
    if (launch.reversedAtBoundary_) {
        reverse();
    }
    launch.extendBefore_ = before && !launch.reversedAtBoundary_;
    return launch;
}

}

#endif
